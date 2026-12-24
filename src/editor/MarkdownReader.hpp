#pragma once

#include <QHash>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTimer>

class Document;

class MarkdownReader final : public QTextBrowser {
    Q_OBJECT
public:
    explicit MarkdownReader(Document& source, QWidget* parent);
    static bool supportsPath(const QString& path);
    void scrollToHeading(const QString& fragment);

signals:
    void focused();
    void fileRequested(const QString& path, const QString& fragment);

protected:
    void focusInEvent(QFocusEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void scrollContentsBy(int dx, int dy) override;
    void showEvent(QShowEvent* event) override;

private:
    void invalidate();
    void render();
    void updateMargins();
    void paintSurface(const QRect& exposed);
    void followLink(const QUrl& link);

    Document& source_;
    QTimer refresh_;
    QHash<QString, QTextBlock> headings_;
    bool dirty_{true};
};
