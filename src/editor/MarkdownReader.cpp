#include "MarkdownReader.hpp"

#include "app/I18n.hpp"
#include "app/ThemeManager.hpp"
#include "app/WorkspaceBackground.hpp"
#include "document/Document.hpp"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QImageReader>
#include <QPaintEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QTextTable>
#include <algorithm>
#include <cmath>

namespace {
constexpr std::size_t maxPreviewBytes = 512 * 1024;
constexpr int readingWidth = 896;
constexpr int quoteIndent = 22;
constexpr auto imageResourcePrefix = "turtle-markdown-image:";

QString relativeFile(const QString& sourcePath, const QUrl& url) {
    const auto path = url.path();
    if (!url.isValid() || !url.isRelative() || !url.authority().isEmpty() ||
        path.isEmpty() || QDir::isAbsolutePath(path) || path.contains(u'\\')) return {};
    return QFileInfo(sourcePath).dir().absoluteFilePath(path);
}

bool isCode(const QTextBlock& block) {
    return block.isValid() && block.blockFormat().hasProperty(QTextFormat::BlockCodeLanguage);
}

bool sameCodeBlock(const QTextBlock& a, const QTextBlock& b) {
    if (!isCode(a) || !isCode(b)) return false;
    const auto left = a.blockFormat();
    const auto right = b.blockFormat();
    return left.property(QTextFormat::BlockCodeLanguage) == right.property(QTextFormat::BlockCodeLanguage) &&
           left.property(QTextFormat::BlockCodeFence) == right.property(QTextFormat::BlockCodeFence) &&
           left.intProperty(QTextFormat::BlockQuoteLevel) == right.intProperty(QTextFormat::BlockQuoteLevel);
}

QColor tint(const QColor& base, const QColor& foreground, qreal amount) {
    return QColor::fromRgbF(std::lerp(base.redF(), foreground.redF(), amount),
                            std::lerp(base.greenF(), foreground.greenF(), amount),
                            std::lerp(base.blueF(), foreground.blueF(), amount));
}

QString headingSlug(QString text) {
    static const QRegularExpression punctuation(QStringLiteral(R"([^\p{L}\p{M}\p{N}\p{Pc}\- ])"));
    return text.toLower().remove(punctuation).replace(u' ', u'-');
}

class MarkdownDocument final : public QTextDocument {
public:
    using QTextDocument::QTextDocument;

    QUrl localImage(const QString& sourcePath, const QString& name) {
        if (images_.contains(name)) return images_.value(name);
        if (images_.size() >= 128) return {};
        const auto url = addLocalImage(relativeFile(sourcePath, QUrl(name)));
        images_.insert(name, url);
        return url;
    }

protected:
    QVariant loadResource(int type, const QUrl&) override {
        if (type != QTextDocument::ImageResource) return {};
        // Qt can lay out an image before its Markdown URL has been rewritten.
        // A non-null placeholder also suppresses the image handler's file fallback.
        static const QImage placeholder = [] {
            QImage image(1, 1, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            return image;
        }();
        return placeholder;
    }

private:
    QUrl addLocalImage(const QString& path) {
        constexpr qint64 maxImageBytes = 16 * 1024 * 1024;
        const QFileInfo file(path);
        if (path.isEmpty() || !file.isFile() || file.size() > maxImageBytes) return {};
        QImageReader reader(path);
        const auto size = reader.size();
        if (size.isEmpty() || qint64(size.width()) * size.height() > 16'000'000) return {};
        const auto scaled = size.scaled(QSize(readingWidth, 1200), Qt::KeepAspectRatio);
        if (scaled.width() < size.width()) reader.setScaledSize(scaled);
        auto image = reader.read();
        if (image.isNull() || image.sizeInBytes() > imageBudget_) return {};
        imageBudget_ -= image.sizeInBytes();
        const QUrl resource(QString::fromLatin1(imageResourcePrefix) + QString::number(images_.size()));
        addResource(QTextDocument::ImageResource, resource, image);
        return resource;
    }

    QHash<QString, QUrl> images_;
    qsizetype imageBudget_{24 * 1024 * 1024};
};

struct StyledSpan {
    int start;
    int length;
    QTextCharFormat format;
};

void styleTables(QTextDocument& document, const QColor& border, const QColor& alternate) {
    for (auto* frame : document.rootFrame()->childFrames()) {
        auto* table = qobject_cast<QTextTable*>(frame);
        if (!table) continue;
        auto format = table->format();
        format.setBorder(1);
        format.setBorderStyle(QTextFrameFormat::BorderStyle_Solid);
        format.setBorderBrush(border);
        format.setBorderCollapse(true);
        format.setCellPadding(8);
        format.setTopMargin(8);
        format.setBottomMargin(12);
        format.setHeaderRowCount(1);
        table->setFormat(format);
        for (int row = 0; row < table->rows(); row += 2) {
            for (int column = 0; column < table->columns(); ++column) {
                auto cell = table->cellAt(row, column);
                auto style = cell.format();
                style.setBackground(alternate);
                cell.setFormat(style);
            }
        }
    }
}
}

MarkdownReader::MarkdownReader(Document& source, QWidget* parent)
    : QTextBrowser(parent), source_(source) {
    setObjectName("markdownReader");
    setAccessibleName(I18n::text("Markdown Preview"));
    setFrameShape(QFrame::NoFrame);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);

    refresh_.setSingleShot(true);
    refresh_.setInterval(100);
    connect(&refresh_, &QTimer::timeout, this, [this] { if (isVisible()) render(); });
    connect(&source_, &Document::changed, this, &MarkdownReader::invalidate);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, &MarkdownReader::invalidate);
    connect(this, &QTextBrowser::anchorClicked, this, &MarkdownReader::followLink);
}

bool MarkdownReader::supportsPath(const QString& path) {
    const auto suffix = QFileInfo(path).suffix().toLower();
    return suffix == "md" || suffix == "markdown";
}

void MarkdownReader::invalidate() {
    dirty_ = true;
    if (isVisible()) refresh_.start();
}

void MarkdownReader::render() {
    refresh_.stop();
    const int scroll = verticalScrollBar()->value();
    const auto& theme = ThemeManager::instance();
    const auto foreground = theme.color("text.primary");
    const auto muted = theme.color("text.muted");
    const auto accent = tint(theme.color("accent"), foreground, 0.30);
    const auto border = tint(theme.color("border"), foreground, 0.16);
    const auto codeBackground = theme.color("editor.currentLine");
    const auto codeFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    auto* page = new MarkdownDocument(this);
    auto bodyFont = QApplication::font();
    bodyFont.setPointSizeF(std::max(11.5, bodyFont.pointSizeF()));
    page->setDefaultFont(bodyFont);
    page->setUndoRedoEnabled(false);
    auto options = page->defaultTextOption();
    options.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    page->setDefaultTextOption(options);
    page->setIndentWidth(24);
    headings_.clear();

    if (source_.buffer().size() > maxPreviewBytes) {
        page->setPlainText(I18n::text("Markdown preview is available for files up to 512 KiB. Use the source editor for this file."));
    } else {
        const auto bytes = source_.buffer().text();
        page->setMarkdown(QString::fromUtf8(bytes.data(), bytes.size()),
                          QTextDocument::MarkdownFeatures(QTextDocument::MarkdownDialectGitHub) |
                          QTextDocument::MarkdownNoHTML);
    }

    QTextCursor cursor(page);
    cursor.beginEditBlock();
    QHash<QString, int> slugCounts;
    for (auto block = page->begin(); block.isValid(); block = block.next()) {
        auto style = block.blockFormat();
        const int heading = style.headingLevel();
        const int quote = style.intProperty(QTextFormat::BlockQuoteLevel);
        const bool code = isCode(block);
        const bool list = block.textList();
        cursor.setPosition(block.position());
        style.setLineHeight(code ? 135 : 155, QTextBlockFormat::ProportionalHeight);
        style.setTopMargin(heading && block.previous().isValid() ? 20 : 0);
        style.setBottomMargin(heading ? 12 : list ? 2 : 13);
        if (!list) style.setMarker(QTextBlockFormat::MarkerType::NoMarker);
        if (quote) {
            style.setLeftMargin(quoteIndent * quote);
            style.setRightMargin(0);
        }
        if (code) {
            const bool continues = sameCodeBlock(block, block.next());
            const bool previous = sameCodeBlock(block.previous(), block);
            style.setNonBreakableLines(false);
            style.setLeftMargin(style.leftMargin() + 12);
            style.setRightMargin(12);
            style.setTopMargin(previous ? 0 : 9);
            style.setBottomMargin(continues ? 0 : 16);
            if (previous && !continues && block.length() == 1)
                style.setLineHeight(1, QTextBlockFormat::FixedHeight);
        }
        cursor.setBlockFormat(style);

        if (heading) {
            const auto base = headingSlug(block.text());
            auto& count = slugCounts[base];
            QString slug = base;
            while (headings_.contains(slug)) slug = base + u'-' + QString::number(++count);
            if (!slug.isEmpty()) headings_.insert(slug, block);
        }
        QList<StyledSpan> spans;
        for (auto it = block.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            const auto format = fragment.charFormat();
            if (heading || quote || code || format.isImageFormat() || format.isAnchor() || format.fontFixedPitch())
                spans.append({fragment.position(), fragment.length(), format});
        }
        for (auto it = spans.crbegin(); it != spans.crend(); ++it) {
            auto format = it->format;
            cursor.setPosition(it->start);
            cursor.setPosition(it->start + it->length, QTextCursor::KeepAnchor);
            if (format.isImageFormat()) {
                auto image = format.toImageFormat();
                const auto resource = page->localImage(source_.filePath(), image.name());
                if (!resource.isEmpty()) {
                    image.setName(resource.toString());
                    cursor.setCharFormat(image);
                } else {
                    QTextCharFormat alt;
                    alt.setForeground(muted);
                    alt.setFontItalic(true);
                    const auto label = image.stringProperty(QTextFormat::ImageAltText);
                    cursor.insertText(label.isEmpty() ? I18n::text("Image unavailable") : label, alt);
                }
                continue;
            }
            if (heading) {
                constexpr qreal scale[] = {1.0, 2.0, 1.5, 1.25, 1.05, 0.95, 0.9};
                format.clearProperty(QTextFormat::FontSizeAdjustment);
                format.setFontPointSize(bodyFont.pointSizeF() * scale[std::clamp(heading, 1, 6)]);
                format.setFontWeight(QFont::DemiBold);
            }
            if (quote || heading >= 6) format.setForeground(muted);
            if (code || format.fontFixedPitch()) {
                format.clearProperty(QTextFormat::FontPixelSize);
                format.setFontFamilies({codeFont.family()});
                format.setFontPointSize(bodyFont.pointSizeF() * 0.9);
                if (!code) format.setBackground(codeBackground);
                format.setForeground(foreground);
            }
            if (format.isAnchor()) {
                format.setForeground(accent);
                format.setFontUnderline(true);
            }
            cursor.setCharFormat(format);
        }
    }
    styleTables(*page, border, codeBackground);
    cursor.endEditBlock();
    setDocument(page);
    updateMargins();
    verticalScrollBar()->setValue(scroll);
    dirty_ = false;
}

void MarkdownReader::updateMargins() {
    auto* frame = document()->rootFrame();
    auto format = frame->frameFormat();
    const int width = viewport()->width();
    const int side = std::max(std::clamp(width / 20, 12, 38), (width - readingWidth) / 2);
    if (format.leftMargin() == side && format.topMargin() == 34) return;
    format.setLeftMargin(side);
    format.setRightMargin(side);
    format.setTopMargin(34);
    format.setBottomMargin(40);
    frame->setFrameFormat(format);
}

void MarkdownReader::showEvent(QShowEvent* event) {
    QTextBrowser::showEvent(event);
    if (dirty_) render();
}

void MarkdownReader::resizeEvent(QResizeEvent* event) {
    QTextBrowser::resizeEvent(event);
    updateMargins();
}

void MarkdownReader::scrollContentsBy(int dx, int dy) {
    QTextBrowser::scrollContentsBy(dx, dy);
    if (WorkspaceBackground::instance().enabled()) viewport()->update();
}

void MarkdownReader::focusInEvent(QFocusEvent* event) {
    QTextBrowser::focusInEvent(event);
    emit focused();
}

void MarkdownReader::paintEvent(QPaintEvent* event) {
    paintSurface(event->rect());
    QTextBrowser::paintEvent(event);
}

void MarkdownReader::paintSurface(const QRect& exposed) {
    QPainter painter(viewport());
    painter.setClipRect(exposed);
    const auto& theme = ThemeManager::instance();
    auto background = theme.color("editor.background");
    background.setAlpha(255);
    WorkspaceBackground::instance().paint(viewport(), painter, exposed, background);
    const auto border = tint(theme.color("border"), theme.color("text.primary"), 0.16);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(theme.color("editor.currentLine"));
    auto* layout = document()->documentLayout();
    const int left = horizontalScrollBar()->value();
    const int top = verticalScrollBar()->value();
    const auto margin = document()->rootFrame()->frameFormat().leftMargin();
    const auto right = document()->textWidth() - margin - left;
    QRectF codeBox;
    for (auto block = cursorForPosition(QPoint(0, 0)).block(); block.isValid(); block = block.next()) {
        const auto rect = layout->blockBoundingRect(block).translated(-left, -top);
        if (rect.top() > exposed.bottom() + 8) break;
        const auto style = block.blockFormat();
        const int quote = style.intProperty(QTextFormat::BlockQuoteLevel);
        if (isCode(block)) {
            const bool continues = sameCodeBlock(block, block.next());
            const bool previous = sameCodeBlock(block.previous(), block);
            if (block.length() != 1 || continues || !previous) {
                QRectF segment(QPointF(margin - left + quote * quoteIndent, rect.top() - 6),
                               QPointF(right, rect.bottom() + 6));
                if (codeBox.isEmpty() && previous) segment.setTop(std::min(segment.top(), -6.0));
                codeBox = codeBox.united(segment);
            }
            if (!continues) {
                painter.drawRoundedRect(codeBox, 6, 6);
                codeBox = {};
            }
        }
        if (style.headingLevel() == 1 || style.headingLevel() == 2)
            painter.fillRect(QRectF(rect.left(), rect.bottom() + 3, rect.width(), 1), border);
        for (int level = 0; level < quote; ++level) {
            const qreal x = margin - left + level * quoteIndent;
            painter.fillRect(QRectF(x, rect.top(), 3, rect.height() + (block.next().isValid() &&
                block.next().blockFormat().intProperty(QTextFormat::BlockQuoteLevel) > level ? style.bottomMargin() : 0)), border);
        }
    }
    if (!codeBox.isEmpty()) {
        codeBox.setBottom(std::max(codeBox.bottom(), exposed.bottom() + 8.0));
        painter.drawRoundedRect(codeBox, 6, 6);
    }
}

void MarkdownReader::scrollToHeading(const QString& fragment) {
    if (dirty_) render();
    if (fragment.isEmpty()) {
        verticalScrollBar()->setValue(0);
    } else if (const auto block = headings_.value(fragment); block.isValid()) {
        verticalScrollBar()->setValue(qRound(document()->documentLayout()->blockBoundingRect(block).top()) - 8);
    }
}

void MarkdownReader::followLink(const QUrl& link) {
    if (link.scheme() == "https" || link.scheme() == "http" || link.scheme() == "mailto") {
        QDesktopServices::openUrl(link);
    } else if (link.isRelative() && link.authority().isEmpty() && link.path().isEmpty() && link.hasFragment()) {
        scrollToHeading(link.fragment());
    } else if (const auto path = relativeFile(source_.filePath(), link); QFileInfo(path).isFile()) {
        emit fileRequested(path, link.fragment());
    }
}
