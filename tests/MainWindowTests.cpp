#include "document/RecoveryStore.hpp"
#include "document/FileState.hpp"
#include "app/MainWindow.hpp"
#include "app/FileOpenApplication.hpp"
#include "app/ShortcutManager.hpp"
#include "debug/DebugPanel.hpp"
#include "git/GitPanel.hpp"
#include "search/SearchPanel.hpp"
#include "terminal/TerminalPanel.hpp"
#include "terminal/TerminalWidget.hpp"
#include "terminal/TerminalSession.hpp"
#include <QToolButton>
#include <QSplitter>
#include <QStackedWidget>
#include "app/ThemeManager.hpp"
#include "app/WorkspaceBackground.hpp"
#include <QImage>
#include "app/I18n.hpp"
#include <QMenuBar>
#include <QComboBox>
#include <QFileDialog>
#include <QFontComboBox>
#include <QFontDatabase>
#include <QFontInfo>
#include <algorithm>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QTabBar>
#include <QListWidget>
#include <QLineEdit>
#include <QLabel>
#include <QFrame>
#include <QMenu>
#include <QCheckBox>
#include "editor/EditorWidget.hpp"
#include "editor/EditorPaneWorkspace.hpp"
#include "language/LspClient.hpp"
#include "language/LanguageRegistry.hpp"
#include "project/ProjectExplorer.hpp"
#include <QDir>
#include <QApplication>
#include <QAction>
#include <QInputDialog>
#include <QMessageBox>
#include <QTreeWidget>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QTextBrowser>
#include <QTextTable>
#include <QStandardPaths>
#include <QTest>
#include <QTimer>
#include <QElapsedTimer>
#include <QFile>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QScrollBar>
#include <QScrollArea>
#include <QStyleOptionSlider>
#include <QWindow>
#include <QSpinBox>
#include <QDebug>
#include <QDateTime>
#include <QJsonObject>
#include <cassert>
static bool waitFor(const std::function<bool()>& predicate) {
    QElapsedTimer timer; timer.start();
    while (!predicate() && timer.elapsed()<10000) { QApplication::processEvents(); QThread::msleep(1); }
    return predicate();
}
static void closeDiscard(MainWindow& window) {
    QTimer responder;responder.setInterval(1);
    QObject::connect(&responder,&QTimer::timeout,[]{
        if(auto* message=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
            if(auto* button=message->button(QMessageBox::Discard))button->click();
    });responder.start();window.close();
    assert(waitFor([&]{const auto editors=window.findChildren<EditorWidget*>();return !window.isVisible() || std::any_of(editors.begin(),editors.end(),[](auto* e){return e->isBusy();});}));
}

static void newFileTests(const QTemporaryDir& directory) {
    const auto project = directory.filePath("new-file-project");
    const auto path = QDir(project).filePath("note.txt");
    assert(QDir().mkpath(project));
    MainWindow window;
    window.openStartupPaths({});
    window.show();
    window.activateWindow();
    assert(waitFor([&] { return window.isActiveWindow(); }));
    auto* tabs = window.findChild<QTabWidget*>("editorTabs");
    assert(tabs && tabs->count() == 0);

    QTest::keyClick(window.windowHandle(), Qt::Key_N, Qt::ControlModifier);
    auto* editor = qobject_cast<EditorWidget*>(tabs->currentWidget());
    assert(tabs->count() == 1 && editor && editor->isVisible() && editor->hasFocus());
    assert(editor->filePath().isEmpty() && editor->byteSize() == 0);
    QTest::keyClicks(editor, "New file");
    window.openPaths({project});

    const auto save = [&](auto respond) {
        window.activateWindow();
        editor->setFocus();
        assert(waitFor([&] { return window.isActiveWindow() && editor->hasFocus(); }));
        QTimer timer;
        QObject::connect(&timer, &QTimer::timeout, [&] {
            auto* modal = QApplication::activeModalWidget();
            if (!modal) return;
            auto* dialog = qobject_cast<QFileDialog*>(modal);
            assert(dialog && dialog->acceptMode() == QFileDialog::AcceptSave);
            assert(dialog->directory().canonicalPath() == QDir(project).canonicalPath());
            timer.stop();
            respond(dialog);
        });
        timer.start(1);
        QTest::keyClick(editor, Qt::Key_S, Qt::ControlModifier);
        assert(!timer.isActive());
    };
    save([](QFileDialog* dialog) { dialog->reject(); });
    assert(editor->isModified() && editor->filePath().isEmpty());
    assert(!QFileInfo::exists(path));

    save([&](QFileDialog* dialog) {
        dialog->selectFile(path);
        static_cast<QDialog*>(dialog)->accept();
    });
    assert(waitFor([&] { return !editor->isBusy() && !editor->isModified() && editor->filePath() == path; }));
    QFile saved(path);
    assert(saved.open(QIODevice::ReadOnly) && saved.readAll() == "New file");
    closeDiscard(window);
}

static void markdownReaderTests(const QTemporaryDir& directory) {
    const auto path = directory.filePath("Guide.MD");
    const auto linkedPath = directory.filePath("linked.markdown");
    const QByteArray source = "# Project guide\n\n"
        "Read the [section](#details) and the [linked guide](linked.markdown#target).\n\n"
        "This is **bold**, with `inline code` and ~~struck text~~.\n\n"
        "> A note from the project.\n\n"
        "- [x] Add a task\n- [ ] Review it\n\n"
        "| Item | State |\n| --- | --- |\n| Reader | Ready |\n\n"
        "```cpp\nint version = 1;\n```\n\n"
        "![Local image](image.png) ![Remote image](https://example.invalid/image.png)\n\n";
    QImage local(32, 24, QImage::Format_RGB32);
    local.fill(Qt::green);
    assert(local.save(directory.filePath("image.png")));
    QFile file(path);
    assert(file.open(QIODevice::WriteOnly));
    const auto contents = source + QByteArray("Intro paragraph.\n\n").repeated(240) + "## Details\n\nEnd of guide.\n";
    assert(file.write(contents) == contents.size());
    file.close();
    QFile linked(linkedPath);
    assert(linked.open(QIODevice::WriteOnly));
    assert(linked.write(QByteArray("Before heading.\n\n").repeated(40) + "## Target\n\nLinked guide.\n") > 0);
    linked.close();

    QSettings().setValue("appearance/theme", "tokyo-night");
    ThemeManager::instance().initialize();
    MainWindow window;
    window.resize(1150, 850);
    window.show();
    window.openPaths({path});
    auto* tabs = window.findChild<QTabWidget*>("editorTabs");
    auto* editor = qobject_cast<EditorWidget*>(tabs->currentWidget());
    auto* action = window.findChild<QAction*>("view.markdownPreview");
    auto* button = window.findChild<QToolButton*>("editorPaneMarkdown");
    assert(editor && action && button);
    assert(waitFor([&] { return action->isEnabled() && button->isVisible(); }));
    auto* minimap = editor->findChild<QWidget*>("editorMiniMap");
    assert(minimap && minimap->isVisible());
    editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    auto* sourceScroll = editor->verticalScrollBar();
    assert(waitFor([&] { return sourceScroll->isVisible() && editor->horizontalScrollBar()->isVisible(); }));
    sourceScroll->setValue(8);
    const int sourceOffset = sourceScroll->value();
    QTest::mouseClick(button, Qt::LeftButton);
    auto* reader = editor->findChild<QTextBrowser*>("markdownReader");
    assert(reader && reader->isVisible() && action->isChecked());
    assert(!minimap->isVisible());
    assert(reader->isReadOnly() && reader->hasFocus());
    assert(reader->document()->begin().blockFormat().headingLevel() == 1);
    assert(qobject_cast<QTextTable*>(reader->document()->rootFrame()->childFrames().value(0)));
    assert(reader->document()->toPlainText().contains("Remote image"));
    const auto graphic = reader->document()->find(QString(QChar::ObjectReplacementCharacter));
    assert(graphic.charFormat().isImageFormat());
    assert(reader->document()->resource(QTextDocument::ImageResource,
        QUrl(graphic.charFormat().toImageFormat().name())).value<QImage>().size() == local.size());
    assert(reader->palette().color(QPalette::Base) == ThemeManager::instance().color("editor.background"));

    window.resize(window.width() + 40, window.height() - 40);
    auto* readerScroll = reader->verticalScrollBar();
    assert(waitFor([&] { return readerScroll->isVisible() && readerScroll->maximum() > 0; }));
    assert(!sourceScroll->isVisible() && !editor->horizontalScrollBar()->isVisible());
    QStyleOptionSlider slider;
    slider.initFrom(readerScroll);
    slider.orientation = Qt::Vertical;
    slider.minimum = readerScroll->minimum();
    slider.maximum = readerScroll->maximum();
    slider.pageStep = readerScroll->pageStep();
    slider.sliderPosition = readerScroll->sliderPosition();
    slider.sliderValue = readerScroll->value();
    const auto thumb = readerScroll->style()->subControlRect(QStyle::CC_ScrollBar, &slider,
                                                             QStyle::SC_ScrollBarSlider, readerScroll);
    assert(!thumb.isEmpty());
    const auto start = readerScroll->mapTo(&window, thumb.center());
    assert(window.childAt(start) == readerScroll);
    const auto end = readerScroll->mapTo(&window, QPoint(thumb.center().x(), readerScroll->height() - 1));
    QTest::mousePress(window.windowHandle(), Qt::LeftButton, Qt::NoModifier, start);
    assert(readerScroll->isSliderDown());
    QTest::mouseMove(window.windowHandle(), end);
    QTest::mouseRelease(window.windowHandle(), Qt::LeftButton, Qt::NoModifier, end);
    assert(readerScroll->value() == readerScroll->maximum());
    const auto lastLine = reader->document()->find("End of guide.");
    assert(!lastLine.isNull() && reader->viewport()->rect().contains(reader->cursorRect(lastLine).center()));
    assert(sourceScroll->value() == sourceOffset);
    readerScroll->setValue(0);

    QImage wallpaper(32, 32, QImage::Format_RGB32);
    const QColor wallpaperColor(37, 46, 66);
    wallpaper.fill(wallpaperColor);
    const auto wallpaperPath = directory.filePath("markdown-wallpaper.png");
    assert(wallpaper.save(wallpaperPath));
    QSettings().setValue("appearance/backgroundImage", wallpaperPath);
    constexpr int opacity = 40;
    QSettings().setValue("appearance/backgroundOpacity", opacity);
    ThemeManager::instance().refreshAppearance();
    assert(WorkspaceBackground::instance().enabled());
    // The preview has 34 px of top padding, directly over the editor's first lines.
    const QPoint top = reader->viewport()->mapTo(&window, QPoint(0, 0));
    const auto snapshot = window.grab().toImage();
    const qreal scale = snapshot.devicePixelRatio();
    const QRect padding(top * scale, QSize(reader->viewport()->width(), 28) * scale);
    const auto base = ThemeManager::instance().color("editor.background");
    const auto closeToBlend = [](int actual, int background, int image) {
        return std::abs(actual - (background * (100 - opacity) + image * opacity) / 100) <= 1;
    };
    for (int y = padding.top(); y <= padding.bottom(); ++y) {
        for (int x = padding.left(); x <= padding.right(); ++x) {
            const auto pixel = snapshot.pixelColor(x, y);
            assert(closeToBlend(pixel.red(), base.red(), wallpaperColor.red()));
            assert(closeToBlend(pixel.green(), base.green(), wallpaperColor.green()));
            assert(closeToBlend(pixel.blue(), base.blue(), wallpaperColor.blue()));
        }
    }
    const auto screenshot = qEnvironmentVariable("TURTLE_CODE_MARKDOWN_SCREENSHOT");
    if (!screenshot.isEmpty()) assert(snapshot.save(screenshot));
    QSettings().remove("appearance/backgroundImage");
    QSettings().remove("appearance/backgroundOpacity");
    ThemeManager::instance().refreshAppearance();

    QTest::keyClicks(reader, "read only");
    assert(editor->document()->buffer().text() == contents.toStdString());
    QTest::keyClick(reader, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
    assert(waitFor([&] { return !reader->isVisible() && !action->isChecked() && editor->hasFocus(); }));
    assert(minimap->isVisible());
    assert(sourceScroll->isVisible() && editor->horizontalScrollBar()->isVisible());
    assert(editor->horizontalScrollBarPolicy() == Qt::ScrollBarAlwaysOn);
    assert(sourceScroll->value() == sourceOffset);
    editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    QTest::keyClick(editor, Qt::Key_End, Qt::ControlModifier);
    QTest::keyClicks(editor, "Unsaved");
    QTest::keyClick(editor, Qt::Key_V, Qt::ControlModifier | Qt::ShiftModifier);
    assert(waitFor([&] { return reader->isVisible() && reader->document()->toPlainText().contains("Unsaved"); }));

    const auto oldBackground = reader->palette().color(QPalette::Base);
    const auto oldLink = reader->document()->find("linked guide").charFormat().foreground().color();
    QSettings().setValue("appearance/theme", "catppuccin-latte");
    ThemeManager::instance().initialize();
    assert(reader->palette().color(QPalette::Base) != oldBackground);
    assert(waitFor([&] {
        return reader->document()->find("linked guide").charFormat().foreground().color() != oldLink;
    }));

    const auto clickLink = [reader](const QString& text) {
        auto cursor = reader->document()->find(text);
        assert(!cursor.isNull());
        cursor.setPosition(cursor.selectionStart() + 1);
        QTest::mouseClick(reader->viewport(), Qt::LeftButton, Qt::NoModifier, reader->cursorRect(cursor).center());
    };
    const auto headingVisible = [](QTextBrowser* preview, const QString& heading) {
        const auto cursor = preview->document()->find(heading);
        return !cursor.isNull() && preview->viewport()->rect().contains(preview->cursorRect(cursor).center());
    };
    reader->verticalScrollBar()->setValue(0);
    clickLink("section");
    assert(waitFor([&] { return headingVisible(reader, "Details"); }));
    reader->verticalScrollBar()->setValue(0);
    clickLink("linked guide");
    assert(waitFor([&] {
        auto* current = qobject_cast<EditorWidget*>(tabs->currentWidget());
        auto* preview = current ? current->findChild<QTextBrowser*>("markdownReader") : nullptr;
        return current && current->filePath() == linkedPath && preview && preview->isVisible() &&
               headingVisible(preview, "Target");
    }));

    window.openPaths({path});
    window.findChild<QAction*>("editor.splitRight")->trigger();
    auto* workspace = window.findChild<EditorPaneWorkspace*>();
    assert(workspace && workspace->panes().size() == 2);
    auto* editingPane = workspace->activePane();
    auto* readingPane = workspace->panes().front();
    assert(editingPane != readingPane);
    auto* splitReader = readingPane->editor()->findChild<QTextBrowser*>("markdownReader");
    assert(splitReader && splitReader->isVisible());
    QTest::keyClick(editingPane->editor(), Qt::Key_End, Qt::ControlModifier);
    QTest::keyClicks(editingPane->editor(), "Split edit");
    assert(waitFor([&] { return splitReader->document()->toPlainText().contains("Split edit"); }));
    closeDiscard(window);
}

static void fileOpenRequestTests(FileOpenApplication& app, const QTemporaryDir& directory) {
    const QString first = directory.filePath("Finder startup Ω.txt");
    const QString second = directory.filePath("Finder running #1.txt");
    const QString third = directory.filePath("Finder running #2.txt");
    for (const auto& path : {first, second, third}) {
        QFile file(path);
        assert(file.open(QIODevice::WriteOnly));
        assert(file.write("Finder\n") == 7);
    }
    QFileOpenEvent startup(first);
    assert(QApplication::sendEvent(&app, &startup));
    const auto startupPaths = app.takeFileOpenRequests();
    assert(startupPaths == QStringList{first});

    MainWindow window;
    window.openStartupPaths(startupPaths);
    window.show();
    int deliveries = 0;
    app.setFileOpenHandler(&window, [&](const QStringList& paths) {
        assert(paths == (QStringList{second, third}));
        ++deliveries;
        window.openPaths(paths);
    });
    QFileOpenEvent request(QUrl::fromLocalFile(second));
    QFileOpenEvent next(QUrl::fromLocalFile(third));
    QFileOpenEvent nonLocal(QUrl("https://example.invalid/file.txt"));
    QApplication::sendEvent(&app, &nonLocal);
    assert(QApplication::sendEvent(&app, &request));
    assert(QApplication::sendEvent(&app, &next));
    assert(waitFor([&] {
        QStringList opened;
        for (auto* editor : window.findChildren<EditorWidget*>())
            if (!editor->isBusy()) opened.append(editor->filePath());
        return opened.contains(first) && opened.contains(second) && opened.contains(third);
    }));
    assert(deliveries == 1);
    closeDiscard(window);
}

static void startupProjectTests(const QTemporaryDir& directory) {
    const auto folder = directory.filePath("sample-project");
    const auto filePath = QDir(folder).filePath("sample.txt");
    assert(QDir().mkpath(folder));
    const auto savedFolder = QFileInfo(folder).canonicalFilePath();
    {
        QFile file(filePath);
        assert(file.open(QIODevice::WriteOnly));
        file.write("sample\n");
    }
    const auto page = [](MainWindow& window) { return window.findChild<QWidget*>("savedProjectsPage"); };
    const auto tree = [](MainWindow& window) { return window.findChild<QTreeWidget*>("savedProjectsList"); };
    const auto sidebar = [](MainWindow& window) { return window.findChild<QWidget*>("sidebarStack"); };
    const auto click = [](MainWindow& window, const char* name) {
        auto* button = window.findChild<QPushButton*>(name);
        assert(button && button->isEnabled());
        button->click();
    };
    const auto createGroup = [&](MainWindow& window, const QString& name) {
        QTimer::singleShot(0, [name] {
            auto* dialog = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            assert(dialog);
            dialog->setTextValue(name);
            dialog->accept();
        });
        click(window, "savedProjectsCreateGroup");
        assert(tree(window)->currentItem()->text(0) == name);
    };
    const auto findItem = [](QTreeWidget* list, const QString& name) {
        const auto items = list->findItems(name, Qt::MatchExactly | Qt::MatchRecursive);
        assert(items.size() == 1);
        return items.front();
    };
    const auto dragItem = [](QTreeWidget* list, QTreeWidgetItem* source, QTreeWidgetItem* target, bool valid = true) {
        list->setCurrentItem(source);
        list->scrollToItem(target);
        const auto position = list->visualItemRect(target).center();
        assert(list->itemAt(position) == target);
        const std::unique_ptr<QMimeData> mime(list->model()->mimeData({list->currentIndex()}));
        assert(mime);
        QDragEnterEvent enter(position, Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list->viewport(), &enter);
        assert(enter.isAccepted());
        QDragMoveEvent move(position, Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list->viewport(), &move);
        assert(move.isAccepted() == valid);
        if (!valid) {
            QDragLeaveEvent leave;
            QApplication::sendEvent(list->viewport(), &leave);
            return;
        }
        QDropEvent drop(position, Qt::MoveAction, mime.get(), Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(list->viewport(), &drop);
        assert(drop.isAccepted() && drop.dropAction() == Qt::MoveAction);
    };
    {
        DebugState state;
        state.points[filePath].insert(1);
        state.disabled[filePath].insert(1);
        state.save(folder);

        MainWindow window;
        window.openStartupPaths({folder, filePath});
        auto* editor = window.findChild<EditorWidget*>();
        assert(editor && waitFor([&] { return !editor->isBusy(); }));
        assert(!window.findChild<DebugPanel*>());
        editor->setNavigationPosition(1, 0);
        QTest::keyClick(editor, Qt::Key_Home);
        QTest::keyClick(editor, Qt::Key_Return);

        window.show();
        auto* debugActivity = window.findChild<QToolButton*>("debugActivity");
        debugActivity->click();
        auto* debug = window.findChild<DebugPanel*>();
        assert(debug && debugActivity->isChecked() && debug->isVisible());
        assert(debug->breakpoints(filePath) == QSet<int>{2});
        assert(debug->disabledBreakpoints(filePath) == QSet<int>{2});
        assert(!window.findChild<SearchPanel*>());

        window.findChild<QToolButton*>("searchActivity")->click();
        auto* search = window.findChild<SearchPanel*>();
        assert(search && search->isVisible());
        assert(window.findChildren<SearchPanel*>().size() == 1);
        assert(window.findChildren<DebugPanel*>().size() == 1);
        closeDiscard(window);
    }
    {
        MainWindow window;
        window.openStartupPaths({});
        window.show();
        assert(page(window)->isVisible() && !sidebar(window)->isVisible());
        assert(window.findChild<ProjectExplorer*>()->roots().isEmpty());
        assert(tree(window)->topLevelItemCount() == 1);
        auto* git = window.findChild<GitPanel*>();
        assert(git && git->service());
        assert(!window.grab().isNull());
        assert(!window.findChild<SearchPanel*>() && !window.findChild<DebugPanel*>() && !git->isUiInitialized());
        assert(waitFor([&] { return window.findChild<SearchPanel*>(); }));
        assert(!window.findChild<DebugPanel*>());
        assert(waitFor([&] { return window.findChild<DebugPanel*>(); }));
        assert(!git->isUiInitialized());
        assert(waitFor([&] { return git->isUiInitialized(); }));
        assert(page(window)->hasFocus() && !sidebar(window)->isVisible());

        createGroup(window, "Work");

        QTimer::singleShot(0, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            assert(dialog);
            dialog->selectFile(folder);
            static_cast<QDialog*>(dialog)->accept();
            QTimer::singleShot(0, [] {
                auto* group = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
                assert(group && group->textValue() == "Work");
                group->accept();
            });
        });
        click(window, "savedProjectsAddFolder");
        assert(tree(window)->currentItem()->text(1) == QDir::toNativeSeparators(savedFolder));
        assert(tree(window)->currentItem()->parent()->text(0) == "Work");

        auto* list = tree(window);
        assert(list->accessibleName() == "Projects");
        dragItem(list, list->currentItem(), list->topLevelItem(0), false);
        dragItem(list, list->currentItem(), list->topLevelItem(1));
        assert(list->currentItem()->parent() == list->topLevelItem(1));
        assert(list->topLevelItem(0)->childCount() == 0 && QFile::exists(filePath));
    }
    {
        MainWindow window;
        window.openStartupPaths({});
        window.show();
        auto* list = tree(window);
        assert(list->topLevelItemCount() == 2);
        assert(list->topLevelItem(0)->childCount() == 0 && list->topLevelItem(1)->childCount() == 1);
        dragItem(list, list->topLevelItem(1)->child(0), list->topLevelItem(0));
        createGroup(window, "Area");
        createGroup(window, "Team");
        dragItem(list, findItem(list, "Team"), findItem(list, "Work"));
        dragItem(list, findItem(list, "Work"), findItem(list, "Area"));
        assert(list->currentItem()->parent() == findItem(list, "Area"));
        dragItem(list, findItem(list, "Area"), findItem(list, "Area"), false);
        dragItem(list, findItem(list, "Area"), findItem(list, "Team"), false);
        dragItem(list, findItem(list, "Team"), findItem(list, "sample-project"), false);
    }
    {
        MainWindow window;
        window.openStartupPaths({});
        window.show();
        auto* list = tree(window);
        assert(list->topLevelItemCount() == 2);
        assert(findItem(list, "Work")->parent() == findItem(list, "Area"));
        assert(findItem(list, "Team")->parent() == findItem(list, "Work"));
        assert(findItem(list, "sample-project")->parent() == findItem(list, "Work"));
        dragItem(list, findItem(list, "sample-project"), findItem(list, "Team"));
        assert(list->currentItem()->parent() == findItem(list, "Team"));
        dragItem(list, findItem(list, "sample-project"), findItem(list, "Work"));
        dragItem(list, findItem(list, "Work"), findItem(list, "Ungrouped"));
        assert(!list->currentItem()->parent() && list->currentItem()->childCount() == 2);
        dragItem(list, findItem(list, "Work"), findItem(list, "Area"));
        assert(window.findChild<QPushButton*>("savedProjectsRemove")->text() == "Delete Group");
        assert(!window.findChild<QPushButton*>("savedProjectsOpen")->isEnabled());
        click(window, "savedProjectsRemove");
        auto* area = findItem(list, "Area");
        assert(list->currentItem() == area);
        assert(findItem(list, "Team")->parent() == area && findItem(list, "sample-project")->parent() == area);
        click(window, "savedProjectsRemove");
        auto* team = findItem(list, "Team");
        assert(!team->parent());
        assert(findItem(list, "sample-project")->parent() == findItem(list, "Ungrouped"));
        list->setCurrentItem(team);
        click(window, "savedProjectsRemove");
        auto* ungrouped = list->topLevelItem(0);
        assert(list->topLevelItemCount() == 1 && ungrouped->childCount() == 1);
        assert(QFile::exists(filePath));

        list->setCurrentItem(ungrouped->child(0));
        click(window, "savedProjectsOpen");
        assert(!page(window)->isVisible() && sidebar(window)->isVisible());
        window.openPaths({filePath});
        assert(sidebar(window)->isVisible());
        assert(waitFor([&] {
            auto* editor = window.findChild<EditorWidget*>();
            return editor && !editor->isBusy() && editor->filePath() == filePath;
        }));
    }
    {
        MainWindow window;
        window.openStartupPaths({});
        window.show();
        auto* ungrouped = tree(window)->topLevelItem(0);
        assert(ungrouped->childCount() == 1);
        tree(window)->setCurrentItem(ungrouped->child(0));
        click(window, "savedProjectsRemove");
        assert(tree(window)->topLevelItem(0)->childCount() == 0 && QFile::exists(filePath));
        QTimer::singleShot(0, [&] {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            assert(dialog);
            dialog->selectFile(filePath);
            static_cast<QDialog*>(dialog)->accept();
        });
        click(window, "savedProjectsOpenFile");
        assert(!page(window)->isVisible() && !sidebar(window)->isVisible());
    }
    {
        MainWindow window;
        window.openStartupPaths({filePath});
        window.show();
        assert(!sidebar(window)->isVisible() && !page(window));
        assert(window.findChild<ProjectExplorer*>()->roots().isEmpty());
        assert(waitFor([&] {
            auto* editor = window.findChild<EditorWidget*>();
            return editor && !editor->isBusy() && editor->filePath() == filePath;
        }));
        auto* editor = window.findChild<EditorWidget*>();
        const auto actions = window.menuBar()->actions().front()->menu()->actions();
        const auto projectsAction = std::find_if(actions.begin(), actions.end(), [](const QAction* action) {
            return action->text() == "Projects";
        });
        assert(projectsAction != actions.end());
        (*projectsAction)->trigger();
        assert(page(window)->isVisible() && !editor->isVisible());
        assert(tree(window)->hasFocus());
        click(window, "savedProjectsBack");
        assert(!page(window)->isVisible() && editor->isVisible() && editor->hasFocus());
        (*projectsAction)->trigger();
        assert(window.findChildren<QWidget*>("savedProjectsPage").size() == 1);
        window.openPaths({filePath});
        assert(!page(window)->isVisible() && editor->isVisible() && !sidebar(window)->isVisible());
    }
    {
        MainWindow window;
        window.openStartupPaths({folder});
        window.show();
        assert(sidebar(window)->isVisible() && !page(window));
        assert(window.findChild<ProjectExplorer*>()->roots() == QStringList{folder});
    }
    const auto missing = directory.filePath("missing-project");
    const auto replacedByFile = directory.filePath("replaced-by-file");
    const auto replacement = directory.filePath("relocated-project");
    assert(QDir().mkpath(replacement));
    const auto savedReplacement = QFileInfo(replacement).canonicalFilePath();
    {
        QFile file(replacedByFile);
        assert(file.open(QIODevice::WriteOnly));
    }
    QSettings().setValue("projects/saved", QVariantMap{
        {"groups", QStringList{"Moved Projects"}},
        {"folders", QVariantMap{{missing, "Moved Projects"}, {replacedByFile, QString{}}, {savedFolder, QString{}}}}
    });
    {
        MainWindow window;
        window.openStartupPaths({});
        window.show();
        auto* list = tree(window);
        auto* project = findItem(list, "missing-project");
        assert(project->toolTip(0).isEmpty());
        list->setCurrentItem(project);
        const auto answerUnavailable = [&](QMessageBox::ButtonRole role, const QString& path) {
            auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            assert(dialog && dialog->text().contains(QDir::toNativeSeparators(path)));
            for (auto* button : dialog->buttons()) {
                if (dialog->buttonRole(button) != role) continue;
                button->click();
                return;
            }
            assert(false);
        };
        QTimer::singleShot(0, [&] { answerUnavailable(QMessageBox::RejectRole, missing); });
        click(window, "savedProjectsOpen");
        assert(page(window)->isVisible() && list->currentItem() == project);

        list->setCurrentItem(findItem(list, "replaced-by-file"));
        QTimer::singleShot(0, [&] { answerUnavailable(QMessageBox::DestructiveRole, replacedByFile); });
        click(window, "savedProjectsOpen");
        assert(list->findItems("replaced-by-file", Qt::MatchExactly | Qt::MatchRecursive).isEmpty());
        assert(QFileInfo(replacedByFile).isFile());

        const auto chooseReplacement = [&](const QString& selectedFolder) {
            QTimer::singleShot(0, [&, selectedFolder] {
                answerUnavailable(QMessageBox::ActionRole, missing);
                QTimer::singleShot(0, [selectedFolder] {
                    auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                    assert(dialog);
                    dialog->selectFile(selectedFolder);
                    static_cast<QDialog*>(dialog)->accept();
                });
            });
            list->setCurrentItem(findItem(list, "missing-project"));
        };
        chooseReplacement(savedFolder);
        QTimer duplicateAnswer;
        QObject::connect(&duplicateAnswer, &QTimer::timeout, [&] {
            auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            if (!dialog || !dialog->button(QMessageBox::Ok)) return;
            assert(dialog->text() == "This folder is already in the project list.");
            dialog->button(QMessageBox::Ok)->click();
        });
        duplicateAnswer.start(1);
        click(window, "savedProjectsOpen");
        duplicateAnswer.stop();
        assert(page(window)->isVisible() && findItem(list, "missing-project"));

        chooseReplacement(replacement);
        click(window, "savedProjectsOpen");
        assert(!page(window)->isVisible() && sidebar(window)->isVisible());
        auto* explorer = window.findChild<ProjectExplorer*>();
        assert(explorer->topLevelItemCount() == 1);
        assert(explorer->topLevelItem(0)->data(0, Qt::UserRole).toString() == savedReplacement);
    }
    {
        MainWindow window;
        window.openStartupPaths({});
        auto* list = tree(window);
        auto* project = findItem(list, "relocated-project");
        assert(project->text(1) == QDir::toNativeSeparators(savedReplacement));
        assert(project->parent()->text(0) == "Moved Projects");
        assert(list->findItems("missing-project", Qt::MatchExactly | Qt::MatchRecursive).isEmpty());
    }
}

static void filePreviewTests(QTemporaryDir& directory) {
    const auto project = directory.filePath("preview-project");
    assert(QDir().mkpath(project));
    const QStringList names{"regular.txt", "first.txt", "second.txt", "third.txt", "split.txt"};
    for (const auto& name : names) {
        QFile file(QDir(project).filePath(name));
        assert(file.open(QIODevice::WriteOnly) && file.write("sample\n") == 7);
    }
    MainWindow window;
    window.show();
    window.openPaths({project});
    auto* tree = window.findChild<ProjectExplorer*>();
    auto* tabs = window.findChild<QTabWidget*>("editorTabs");
    auto* title = window.findChild<QToolButton*>("editorPaneTitle");
    const auto findFile = [&](const QString& name) {
        return tree->findItems(name, Qt::MatchExactly | Qt::MatchRecursive).value(0);
    };
    assert(waitFor([&] {
        return std::all_of(names.begin(), names.end(), [&](const auto& name) { return findFile(name); });
    }));
    const auto clickFile = [&](const QString& name, bool twice = false) {
        const auto point = tree->visualItemRect(findFile(name)).center();
        if (twice) QTest::mouseDClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        else QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, point);
    };
    const auto setPreviewSettings = [&](bool enabled, bool pin, bool save = true) {
        QTimer::singleShot(0, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            dialog->findChild<QListWidget*>("settingsSections")->setCurrentRow(4);
            auto* preview = dialog->findChild<QCheckBox*>("settingsPreviewFiles");
            auto* pinOnEdit = dialog->findChild<QCheckBox*>("settingsPinPreviewOnEdit");
            assert(preview->isChecked() == QSettings().value("editor/previewFiles", false).toBool());
            assert(pinOnEdit->isEnabled() == preview->isChecked());
            assert(pinOnEdit->isChecked() == QSettings().value("editor/pinPreviewOnEdit", true).toBool());
            if (enabled) {
                preview->setChecked(true);
                assert(pinOnEdit->isEnabled());
                pinOnEdit->setChecked(pin);
            } else {
                preview->setChecked(false);
                assert(!pinOnEdit->isEnabled());
            }
            if (save) dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            else dialog->reject();
        });
        window.findChild<QAction*>("settings.open")->trigger();
    };
    const auto waitForCurrent = [&](const QString& name, int count) {
        assert(waitFor([&] {
            auto* editor = qobject_cast<EditorWidget*>(tabs->currentWidget());
            return editor && !editor->isBusy() && QFileInfo(editor->filePath()).fileName() == name && tabs->count() == count;
        }));
        return qobject_cast<EditorWidget*>(tabs->currentWidget());
    };
    const auto isPreview = [&] { return title->accessibleName().startsWith(QStringLiteral("Preview of ")); };

    clickFile("regular.txt");
    waitForCurrent("regular.txt", 1);
    assert(!isPreview());
    setPreviewSettings(true, true, false);
    assert(!QSettings().value("editor/previewFiles", false).toBool());
    setPreviewSettings(true, true);

    clickFile("first.txt");
    clickFile("second.txt");
    auto* second = waitForCurrent("second.txt", 2);
    assert(isPreview());
    second->setNavigationPosition(1, 4);
    const auto position = second->navigationPosition();
    clickFile("second.txt", true);
    assert(waitForCurrent("second.txt", 2) == second && !isPreview() && second->navigationPosition() == position);
    clickFile("third.txt");
    auto* third = waitForCurrent("third.txt", 3);
    assert(isPreview());
    window.activateWindow();
    third->setFocus();
    QApplication::processEvents();
    QTest::keyPress(third, Qt::Key_Tab, Qt::ControlModifier);
    auto* list = window.findChild<QListWidget*>("openFileSwitchList");
    assert(list->isVisible() && list->count() == 2 && list->currentItem()->text() == "second.txt");
    QTest::keyRelease(list, Qt::Key_Control);
    waitForCurrent("second.txt", 2);

    clickFile("first.txt");
    auto* first = waitForCurrent("first.txt", 3);
    QTest::keyClick(first, Qt::Key_X);
    assert(first->isModified() && !isPreview());
    clickFile("regular.txt");
    waitForCurrent("regular.txt", 3);
    assert(!isPreview());

    setPreviewSettings(true, false);
    clickFile("third.txt");
    third = waitForCurrent("third.txt", 4);
    QTest::keyClick(third, Qt::Key_X);
    assert(third->isModified() && isPreview());
    QTimer responder;
    auto answer = QMessageBox::Cancel;
    QObject::connect(&responder, &QTimer::timeout, [&] {
        if (auto* dialog = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            if (auto* button = dialog->button(answer)) button->click();
        }
    });
    responder.start(1);
    clickFile("regular.txt");
    assert(waitForCurrent("third.txt", 4) == third && third->isModified() && isPreview());
    answer = QMessageBox::Save;
    clickFile("regular.txt");
    waitForCurrent("regular.txt", 3);
    responder.stop();
    QFile saved(QDir(project).filePath("third.txt"));
    assert(saved.open(QIODevice::ReadOnly) && saved.readAll() == "xsample\n");

    clickFile("third.txt");
    waitForCurrent("third.txt", 4);
    setPreviewSettings(false, false);
    assert(!isPreview());
    clickFile("regular.txt");
    auto* regular = waitForCurrent("regular.txt", 4);

    setPreviewSettings(true, false);
    window.findChild<QAction*>("editor.splitRight")->trigger();
    auto* workspace = window.findChild<EditorPaneWorkspace*>();
    auto* right = workspace->activePane();
    auto* left = workspace->panes().front();
    assert(left && right && left != right);
    clickFile("split.txt");
    waitForCurrent("split.txt", 5);
    window.activateWindow();
    left->editor()->setFocus();
    assert(waitForCurrent("regular.txt", 5) == regular && right->editor()->filePath().endsWith("/split.txt"));
    right->editor()->setFocus();
    clickFile("regular.txt");
    waitForCurrent("regular.txt", 4);
    assert(workspace->panes().size() == 2);
    clickFile("split.txt");
    waitForCurrent("split.txt", 5);
    closeDiscard(window);
    QDir recoveryRoot(RecoveryStore::rootDirectory());
    assert(recoveryRoot.entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty());
}

static void externalFileTests(QTemporaryDir& directory) {
    const auto path = directory.filePath("external.txt");
    const auto write = [&](const QByteArray& text, bool atomic = false) {
        if (atomic) {
            QSaveFile file(path); assert(file.open(QIODevice::WriteOnly));
            assert(file.write(text) == text.size()); assert(file.commit());
        } else {
            QFile file(path); assert(file.open(QIODevice::WriteOnly));
            assert(file.write(text) == text.size());
        }
    };
    write("one\ntwo\nthree\n");
    MainWindow window; window.show(); window.openPaths({path});
    auto* editor = window.findChild<EditorWidget*>(); assert(editor);
    assert(waitFor([&] { return !editor->isBusy(); }));
    auto text = [&] { return QByteArray::fromStdString(editor->document()->buffer().text()); };
    auto conflict = [&]() -> QMessageBox* {
        for (auto* message : window.findChildren<QMessageBox*>("externalFileConflict"))
            if (message->isVisible()) return message;
        return nullptr;
    };
    auto click = [&](QMessageBox::ButtonRole role) {
        auto* message = conflict(); assert(message);
        for (auto* button : message->buttons())
            if (message->buttonRole(button) == role) { button->click(); return; }
        assert(false);
    };
    auto* debounce = window.findChild<QTimer*>("externalFileDebounce"); assert(debounce);
    // Complete initial watch registration before writing.
    assert(waitFor([&] { return !debounce->isActive(); }));
    editor->setNavigationPosition(2, 2);
    write("new one\nnew two\nnew three\n");
    assert(waitFor([&] { return text().startsWith("new one"); }));
    assert(!editor->isModified() && editor->navigationPosition() == QPoint(2, 2));
    assert(editor->document()->diskState == diskFileState(path));
    editor->documentUndo(); assert(text().startsWith("new one"));
    // Atomic saves replace the inode; subsequent saves must still be observed.
    write("atomic one\n", true);
    assert(waitFor([&] { return text() == "atomic one\n"; }));
    write("atomic two\n", true);
    assert(waitFor([&] { return text() == "atomic two\n"; }));
    // A reload clears Undo rather than permitting a return to stale content.
    QTest::keyClick(editor, Qt::Key_X); assert(editor->isModified());
    editor->documentUndo(); assert(!editor->isModified());
    write("after undo\n");
    assert(waitFor([&] { return text() == "after undo\n"; }));
    editor->documentUndo(); assert(text() == "after undo\n" && !editor->isModified());

    QTest::keyClick(editor, Qt::Key_Y); const auto local = text();
    write("outside with conflict\n");
    assert(waitFor([&] { return conflict() && conflict()->isVisible(); }));
    assert(text() == local && editor->isModified());
    click(QMessageBox::RejectRole);
    assert(waitFor([&] { return !conflict(); }));
    // Keeping the local copy suppresses repeated prompts but keeps Save's protection.
    QTest::qWait(2300); assert(!conflict() && text() == local);
    assert(editor->document()->diskState != diskFileState(path));
    QTimer cancel; cancel.setInterval(1);
    QObject::connect(&cancel, &QTimer::timeout, [] {
        if (auto* message = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
            if (auto* button = message->button(QMessageBox::Cancel)) button->click();
    });
    QAction* save = nullptr;
    for (auto* a : window.findChildren<QAction*>()) if (a->text() == "&Save") save = a;
    assert(save); cancel.start(); save->trigger(); cancel.stop();
    assert(text() == local && editor->isModified());
    // A newer external version offers a fresh choice.
    write("reload accepted\n", true);
    assert(waitFor([&] { return conflict() && conflict()->isVisible(); }));
    click(QMessageBox::DestructiveRole);
    assert(waitFor([&] { return text() == "reload accepted\n" && !editor->isModified(); }));
    assert(waitFor([&] { return !conflict(); }));
    // Busy documents defer synchronization until the operation finishes.
    editor->setBusy(true); write("deferred\n"); QTest::qWait(700);
    assert(text() == "reload accepted\n"); editor->setBusy(false);
    assert(waitFor([&] { return text() == "deferred\n"; }));
    // Never install an asynchronous result over edits made after accepting Reload.
    QTest::keyClick(editor, Qt::Key_Z); write("racing reload\n");
    assert(waitFor([&] { return conflict() && conflict()->isVisible(); }));
    click(QMessageBox::DestructiveRole);
    QTest::keyClick(editor, Qt::Key_Q); const auto newerLocal = text();
    assert(waitFor([&] { return conflict() && conflict()->isVisible(); }));
    assert(text() == newerLocal && editor->isModified());
    click(QMessageBox::DestructiveRole);
    assert(waitFor([&] { return text() == "racing reload\n" && !editor->isModified(); }));
    assert(waitFor([&] { return !conflict(); }));
    // A deleted clean file becomes an unsaved copy and survives; Save recreates it.
    assert(QFile::remove(path));
    assert(waitFor([&] { return editor->isModified(); }));
    assert(editor->filePath() == path && text() == "racing reload\n");
    QTimer overwrite; overwrite.setInterval(1);
    QObject::connect(&overwrite, &QTimer::timeout, [] {
        if (auto* message = qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))
            for (auto* button : message->buttons())
                if (message->buttonRole(button) == QMessageBox::DestructiveRole) { button->click(); break; }
    });
    overwrite.start(); save->trigger();
    assert(waitFor([&] { return !editor->isBusy(); })); overwrite.stop();
    assert(QFileInfo::exists(path) && !editor->isModified());
    // Our own save does not trigger a spurious reload or clear its Undo history.
    QTest::qWait(600); QTest::keyClick(editor, Qt::Key_W); save->trigger();
    assert(waitFor([&] { return !editor->isBusy(); })); QTest::qWait(600);
    assert(!conflict() && !editor->isModified());
    editor->documentUndo(); assert(editor->isModified());
    // Undo back to the saved state before another external update.
    editor->documentUndo(true); assert(!editor->isModified());
    write("still watching\n", true);
    assert(waitFor([&] { return text() == "still watching\n"; }));
    // Losing the parent directory must not hang the watcher reconciliation.
    const auto folder = directory.filePath("vanishing"); assert(QDir().mkpath(folder));
    const auto nested = folder + "/nested.txt";
    { QFile file(nested); assert(file.open(QIODevice::WriteOnly)); file.write("nested\n"); }
    window.openPaths({nested});
    auto* tabs = window.findChild<QTabWidget*>();
    auto* nestedEditor = qobject_cast<EditorWidget*>(tabs->currentWidget()); assert(nestedEditor);
    assert(waitFor([&] { return !nestedEditor->isBusy(); }));
    assert(QDir(folder).removeRecursively());
    assert(waitFor([&] { return nestedEditor->isModified(); }));
    assert(nestedEditor->document()->buffer().text() == "nested\n");
    closeDiscard(window);
}

static void safetyTests(QTemporaryDir& directory) {
    const auto write=[&](const QString& path,const QByteArray& text){QFile file(path);assert(file.open(QIODevice::WriteOnly));assert(file.write(text)==text.size());};
    const auto read=[](const QString& path){QFile file(path);assert(file.open(QIODevice::ReadOnly));return file.readAll();};
    const auto action=[](MainWindow& window,const QString& text){for(auto* a:window.findChildren<QAction*>())if(a->text()==text)return a;assert(false);return static_cast<QAction*>(nullptr);};
    const auto first=directory.filePath("first.txt"),second=directory.filePath("second.txt");
    write(first,"first\n");write(second,"second\n");
    {
        MainWindow window;window.show();window.openPaths({first,second});
        auto* tabs=window.findChild<QTabWidget*>();assert(tabs);
        assert(waitFor([&]{for(auto* e:window.findChildren<EditorWidget*>())if(e->isBusy())return false;return true;}));
        auto* editor=qobject_cast<EditorWidget*>(tabs->widget(0));assert(editor);
        editor->setNavigationPosition(1,1);QTest::keyClick(editor,Qt::Key_X);assert(editor->isModified());
        QTimer responder;responder.setInterval(1);
        QObject::connect(&responder,&QTimer::timeout,[]{if(auto* m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))if(auto* b=m->button(QMessageBox::Cancel))b->click();});
        responder.start();window.close();responder.stop();
        assert(window.isVisible() && tabs->count()==2 && editor->isModified() && editor->isEnabled());
        // Quit must use exactly the same confirmation path.
        responder.start();action(window,"&Quit")->trigger();responder.stop();assert(window.isVisible() && editor->isModified());
        // Saving on exit completes asynchronously before the window disappears.
        QTimer saver;saver.setInterval(1);
        QObject::connect(&saver,&QTimer::timeout,[]{if(auto* m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))if(auto* b=m->button(QMessageBox::Save))b->click();});
        saver.start();window.close();window.openPaths({directory.filePath("should-not-open.txt")});assert(tabs->count()==2);assert(waitFor([&]{return !window.isVisible();}));saver.stop();
        assert(read(first)=="xfirst\n");
    }
    {
        MainWindow window;window.show();window.openPaths({first});
        auto* editor=window.findChild<EditorWidget*>();assert(editor);
        assert(waitFor([&]{return !editor->isBusy();}));
        QTest::keyClick(editor,Qt::Key_Y);assert(editor->isModified());
        write(first,"external\n");
        QTimer cancel;cancel.setInterval(1);
        QObject::connect(&cancel,&QTimer::timeout,[]{if(auto* m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))if(auto* b=m->button(QMessageBox::Cancel))b->click();});
        cancel.start();action(window,"&Save")->trigger();cancel.stop();
        assert(read(first)=="external\n" && editor->isModified());
        QTimer overwrite;overwrite.setInterval(1);
        QObject::connect(&overwrite,&QTimer::timeout,[]{if(auto* m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))for(auto* b:m->buttons())if(m->buttonRole(b)==QMessageBox::DestructiveRole)b->click();});
        overwrite.start();action(window,"&Save")->trigger();overwrite.stop();
        assert(waitFor([&]{return !editor->isBusy();}));assert(!editor->isModified() && read(first)=="yxfirst\n");
        // An unwritable destination keeps both the document and its modified state.
        const auto impossible=directory.filePath("missing-parent/file.txt");
        editor->updateFilePathAfterRename(impossible);QTest::keyClick(editor,Qt::Key_Z);
        QTimer errors;errors.setInterval(1);
        QObject::connect(&errors,&QTimer::timeout,[]{if(auto* m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))if(auto* b=m->button(QMessageBox::Ok))b->click();});
        errors.start();action(window,"&Save")->trigger();assert(waitFor([&]{return !editor->isBusy();}));errors.stop();
        assert(editor->isModified() && !QFileInfo::exists(impossible));closeDiscard(window);
    }
    // Backup preference: Cancel, persistence, disabled writes and re-enabling.
    {
        QDir(RecoveryStore::rootDirectory()).removeRecursively();
        MainWindow window;window.show();window.openPaths({first});
        auto* editor=window.findChild<EditorWidget*>();assert(editor);
        assert(waitFor([&]{return !editor->isBusy();}));
        const auto setBackups=[&](bool enabled,bool save) {
            QTimer::singleShot(0,[&,enabled,save] {
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());assert(dialog);
                auto* checkbox=dialog->findChild<QCheckBox*>("recoveryEnabled");assert(checkbox);
                assert(checkbox->isChecked()==QSettings().value("editor/recoveryEnabled",true).toBool());
                checkbox->setChecked(enabled);
                if(save)dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
                else dialog->reject();
            });
            window.findChild<QAction*>("settings.open")->trigger();
        };
        setBackups(false,false);assert(QSettings().value("editor/recoveryEnabled",true).toBool());
        setBackups(false,true);assert(!QSettings().value("editor/recoveryEnabled",true).toBool());
        const auto id=editor->property("recoveryId").toString();
        auto* debounce=window.findChild<QTimer*>("recoveryDebounce");assert(debounce);debounce->setInterval(1);
        QTest::keyClick(editor,Qt::Key_A);debounce->start();
        assert(waitFor([&]{return !debounce->isActive();}));
        assert(!QFileInfo::exists(RecoveryStore::rootDirectory()));
        setBackups(true,true);assert(QSettings().value("editor/recoveryEnabled",false).toBool());
        QString base;
        assert(waitFor([&] {
            const QDir root(RecoveryStore::rootDirectory());
            const auto directories = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            if (directories.size() != 1) return false;
            base = root.filePath(directories.front());
            const auto state = RecoveryStore::readObject(base + "/session.json");
            const auto documents = state["documents"].toArray();
            return documents.size() == 1 && documents.first().toObject()["modified"].toBool()
                && !state.contains("roots") && !state.contains("clean");
        }));
        const auto payload=read(base+"/"+id+".data");
        setBackups(false,true);QTest::keyClick(editor,Qt::Key_B);debounce->start();
        assert(waitFor([&]{return !debounce->isActive();}));
        // Disabling backups preserves the existing checkpoint.
        QApplication::processEvents();assert(read(base+"/"+id+".data")==payload);
        setBackups(false,false);assert(!QSettings().value("editor/recoveryEnabled",true).toBool());
        setBackups(true,true);closeDiscard(window);
        assert(!QFileInfo::exists(base));
    }
    // Exercise the actual automatic checkpoint pipeline and its disk-error notice.
    {
        QDir(RecoveryStore::rootDirectory()).removeRecursively();
        MainWindow window;window.show();window.openPaths({first});
        auto* editor=window.findChild<EditorWidget*>();assert(editor);
        assert(waitFor([&]{return !editor->isBusy();}));
        const auto root = RecoveryStore::rootDirectory();
        const auto id=editor->property("recoveryId").toString();
        auto* debounce=window.findChild<QTimer*>("recoveryDebounce");assert(debounce);debounce->setInterval(1);
        assert(QDir().mkpath(QFileInfo(root).absolutePath()));
        write(root, "block the first checkpoint");
        QTest::keyClick(editor,Qt::Key_A);
        assert(waitFor([&]{auto* label=window.findChild<QLabel*>("recoveryWarning");return label && label->isVisible();}));
        assert(editor->isModified());
        assert(QFile::remove(root));
        QTest::keyClick(editor,Qt::Key_B);
        QString directoryPath;
        assert(waitFor([&] {
            const QDir directory(root);
            const auto entries = directory.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
            if (entries.size() != 1) return false;
            directoryPath = directory.filePath(entries.front());
            return QFileInfo::exists(directoryPath + "/session.json")
                && !window.findChild<QLabel*>("recoveryWarning")->isVisible();
        }));
        PieceTreeBuffer restored;QJsonObject metadata;QString error;
        assert(RecoveryStore::restoreDocument(directoryPath,id,restored,metadata,error));
        assert(restored.text()==editor->document()->buffer().text());
        const auto size=QFileInfo(directoryPath+"/"+id+".data").size();
        QTest::keyClick(editor,Qt::Key_C);
        assert(waitFor([&]{return QFileInfo(directoryPath+"/"+id+".data").size()>size;}));
        closeDiscard(window);
        assert(!QFileInfo::exists(directoryPath));
    }
    // Restore a crash checkpoint after an external edit: never overwrite either version.
    const auto recoveryRoot=RecoveryStore::rootDirectory();
    QDir(recoveryRoot).removeRecursively();
    QString abandoned;
    {
        RecoveryStore store;abandoned=store.directory();
        PieceTreeBuffer text("\xef\xbb\xbfнесохранённый текст\r\nsecond line\r\n");
        assert(store.writeDocument("lost",text,{{"path",first},{"diskState",QString::fromLatin1(diskFileState(first))}}).isEmpty());
        assert(store.writeSession({{"clean",false},{"time","1"},{"active","lost"},{"roots",QJsonArray{directory.path()}},
            {"documents",QJsonArray{QJsonObject{{"id","lost"},{"path",first},{"modified",true},{"line",2},{"column",3},{"vertical",0},{"horizontal",0}},
                                    QJsonObject{{"id","saved"},{"path",second},{"modified",false}}}}}).isEmpty());
    }
    write(first,"changed while editor was closed\n");
    {
        QSettings().setValue("editor/recoveryEnabled", false);
        MainWindow window;window.openStartupPaths({});window.show();
        QTimer restore;restore.setInterval(1);
        QObject::connect(&restore,&QTimer::timeout,[]{if(auto* m=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))for(auto* b:m->buttons())if(m->buttonRole(b)==QMessageBox::AcceptRole)b->click();});
        restore.start();window.restoreUnsavedDocuments();restore.stop();
        assert(waitFor([&]{auto* e=window.findChild<EditorWidget*>();return e && !e->isBusy();}));
        auto* editor=window.findChild<EditorWidget*>();assert(editor->isModified());
        assert(window.findChild<QTabWidget*>("editorTabs")->count() == 1);
        assert(window.findChild<ProjectExplorer*>()->topLevelItemCount() == 0);
        assert(editor->document()->buffer().text()=="\xef\xbb\xbfнесохранённый текст\r\nsecond line\r\n");
        assert(editor->navigationPosition()==QPoint(2,3));
        assert(read(first)=="changed while editor was closed\n");
        assert(editor->document()->diskState!=diskFileState(first));
        closeDiscard(window);
        assert(!QFileInfo::exists(abandoned + "/lost.json"));
        assert(!QFileInfo::exists(abandoned + "/lost.data"));
        assert(QDir(recoveryRoot).entryList(QDir::Dirs|QDir::NoDotAndDotDot)
            == QStringList{QFileInfo(abandoned).fileName()});
        QSettings().remove("editor/recoveryEnabled");
    }
    // A regular close writes no session, and a legacy clean session is ignored at startup.
    QDir(recoveryRoot).removeRecursively();
    {
        MainWindow window;window.show();window.openPaths({directory.path(),first,second});
        assert(waitFor([&]{for(auto* e:window.findChildren<EditorWidget*>())if(e->isBusy())return false;return true;}));
        auto* tabs=window.findChild<QTabWidget*>();tabs->setCurrentIndex(0);
        auto* editor=qobject_cast<EditorWidget*>(tabs->widget(0));editor->setNavigationPosition(1,4);
        closeDiscard(window);
        assert(!QFileInfo::exists(recoveryRoot));
    }
    {
        RecoveryStore legacy;
        assert(legacy.writeSession({{"clean", true}, {"roots", QJsonArray{directory.path()}},
            {"documents", QJsonArray{QJsonObject{{"path", first}, {"line", 1}, {"column", 4}}}}}).isEmpty());
    }
    {
        MainWindow window;
        window.openStartupPaths({});
        window.show();
        window.restoreUnsavedDocuments();
        assert(window.findChild<QWidget*>("savedProjectsPage")->isVisible());
        assert(!window.findChild<EditorWidget*>());
    }
}
#include "MemoryWorkload.hpp"
#include "FormattingTests.hpp"
#include "CommandPaletteTests.hpp"
#include "VimWindowTests.hpp"
#include "VimWorkspaceTests.hpp"
#include "VimInsertWindowTests.hpp"
#include "VimStage11WindowTests.hpp"
#include "ProjectScaleWindowTests.hpp"
#include "GitWindowTests.hpp"

static void terminalWindowTests(const QTemporaryDir& directory) {
    // This layout check measures the editor with the optional outline closed.
    QSettings().setValue("view/outline", false);
    if (!qEnvironmentVariableIsEmpty("TURTLE_CODE_TERMINAL_SCREENSHOT")) {
        I18n::saveLanguage("ru"); I18n::initialize();
        QSettings().setValue("appearance/theme", "tokyo-night");
        QSettings().setValue("appearance/backgroundImage", qEnvironmentVariable("TURTLE_CODE_TERMINAL_BACKGROUND"));
        QSettings().setValue("appearance/backgroundOpacity", 15);
    }
    ThemeManager::instance().initialize();
    const auto project = directory.filePath("terminal project space");
    assert(QDir().mkpath(project));
    const auto path = project + "/file.txt";
    { QFile file(path); assert(file.open(QIODevice::WriteOnly)); assert(file.write("unchanged\n") == 10); }
    QSettings().setValue("fonts/terminal/size", 17);
    MainWindow window; window.resize(1200, 850); window.show(); window.activateWindow(); window.openPaths({project, path});
    auto* editor = window.findChild<EditorWidget*>();
    assert(editor && waitFor([&] { return !editor->isBusy(); }));
    editor->setFocus(); QApplication::processEvents();
    auto* toggle = window.findChild<QAction*>("view.terminal"); assert(toggle);
    assert(toggle->shortcut() == QKeySequence("Ctrl+`"));
    assert(!window.findChild<TerminalPanel*>());
    auto* workspace = window.findChild<QSplitter*>("workspaceSplitter"); assert(workspace);
    auto* sidebar = workspace->widget(0);
    auto bounds = [&window](QWidget* widget) { return QRect(widget->mapTo(&window, QPoint()), widget->size()); };
    const auto sidebarBefore = bounds(sidebar);
    const auto navigate = [](QWidget* source, Qt::Key destination) {
        QTest::keyClick(source, Qt::Key_Apostrophe, Qt::ControlModifier);
        QTest::keyClick(source, destination);
    };
    navigate(editor, Qt::Key_J);
    auto* panel = window.findChild<TerminalPanel*>(); assert(panel && panel->isVisible());
    auto checkLayout = [&] {
        QApplication::processEvents();
        const auto treeBounds = bounds(sidebar);
        const auto editorBounds = bounds(editor->parentWidget());
        const auto panelBounds = bounds(panel);
        assert(treeBounds.right() < panelBounds.left());
        assert(editorBounds.left() == panelBounds.left());
        assert(editorBounds.right() == panelBounds.right());
        assert(editorBounds.bottom() < panelBounds.top());
        assert(treeBounds.bottom() == panelBounds.bottom());
    };
    checkLayout();
    assert(bounds(sidebar) == sidebarBefore);
    auto* panelTabs = panel->findChild<QTabWidget*>("terminalTabs"); assert(panelTabs);
    assert(waitFor([&] { return panelTabs->count() == 3; }));
    assert(panelTabs->tabPosition() == QTabWidget::North);
    assert(bounds(panelTabs->tabBar()).top() < bounds(panelTabs->currentWidget()).top());
    assert(panelTabs->tabText(0) == I18n::text("OUTPUT"));
    assert(panelTabs->tabText(1) == I18n::text("DEBUG CONSOLE"));
    assert(panelTabs->tabText(2) == I18n::text("TERMINAL"));
    assert(panelTabs->currentWidget() == panel->terminal());
    assert(!panelTabs->widget(1)->isVisible());
    assert(waitFor([&] { return panel->findChild<QLabel*>("terminalShellName")->text()
                                == QFileInfo(panel->session()->program()).fileName(); }));
    auto* area = window.findChild<QMainWindow*>("editorArea"); assert(area);
    area->resizeDocks({panel}, {200}, Qt::Vertical);
    checkLayout();
    assert(bounds(sidebar) == sidebarBefore);
    window.resize(950, 650); checkLayout();
    workspace->setSizes({220, 730}); checkLayout();
    window.resize(1200, 850); checkLayout();
    auto* terminal = panel->terminal();
    assert(terminal->font().pointSize() == 17);
    assert(waitFor([&] { return panel->session()->processId() > 0; }));
    const auto pid = panel->session()->processId();
    assert(terminal->hasFocus());
    panel->session()->write("printf '\\120\\122\\117\\112\\105\\103\\124\\n'; pwd\n");
    const bool projectReady = waitFor([&] { return terminal->screenText().contains("PROJECT\n") && terminal->screenText().contains(project); });
    if (!projectReady) qDebug() << "Terminal" << terminal->rows() << terminal->columns() << terminal->screenText();
    if (!qEnvironmentVariableIsEmpty("TURTLE_CODE_TERMINAL_SCREENSHOT")) {
        assert(projectReady);
        assert(window.grab().save(qEnvironmentVariable("TURTLE_CODE_TERMINAL_SCREENSHOT")));
        closeDiscard(window); return;
    }
    assert(projectReady);
    const auto terminalBounds = bounds(panel);
    const auto editorPosition = editor->navigationPosition();
    QSignalSpy input(terminal, &TerminalWidget::input);
    navigate(terminal, Qt::Key_Escape);
    assert(terminal->hasFocus() && input.isEmpty());
    QTest::keyClick(terminal, Qt::Key_W, Qt::ControlModifier);
    assert(input.size() == 1 && input.takeFirst().at(0).toByteArray() == "\x17");
    navigate(terminal, Qt::Key_Return);
    assert(terminal->hasFocus() && !input.isEmpty());
    input.clear();
    navigate(terminal, Qt::Key_K);
    assert(editor->hasFocus() && panel->isVisible() && input.isEmpty());
    navigate(editor, Qt::Key_J);
    auto* tree = window.findChild<ProjectExplorer*>();
    assert(terminal->hasFocus() && tree);
    navigate(terminal, Qt::Key_H);
    assert(tree->hasFocus() && panel->isVisible() && input.isEmpty());
    navigate(tree, Qt::Key_L);
    assert(editor->hasFocus() && tree->isVisible());
    navigate(editor, Qt::Key_J);
    QTest::keyClick(terminal, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    assert(editor->hasFocus() && panel->isVisible() && bounds(panel) == terminalBounds);
    QTest::keyClick(editor, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    assert(terminal->hasFocus() && panel->session()->processId() == pid);
    QTest::keyClick(terminal, Qt::Key_F6);
    assert(editor->hasFocus() && editor->navigationPosition() == editorPosition && panel->isVisible());
    QTest::keyClick(editor, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    assert(terminal->hasFocus());
    QTest::keyClick(terminal, Qt::Key_E, Qt::ControlModifier | Qt::ShiftModifier);
    assert(tree->hasFocus() && panel->isVisible());
    QTest::keyClick(tree, Qt::Key_T, Qt::ControlModifier | Qt::ShiftModifier);
    assert(terminal->hasFocus() && panel->session()->processId() == pid);
    QTest::keyClick(terminal, Qt::Key_QuoteLeft, Qt::ControlModifier);
    assert(!panel->isVisible());
    assert(editor->hasFocus());
    panel->session()->write("printf '\\110\\111\\104\\104\\105\\116\\n'\n");
    assert(waitFor([&] { return terminal->screenText().contains("HIDDEN\n"); }));
    QTest::keyClick(editor, Qt::Key_QuoteLeft, Qt::ControlModifier);
    assert(panel->isVisible() && panel->session()->processId() == pid && terminal->hasFocus());
    assert(terminal->screenText().contains("HIDDEN\n"));
    checkLayout();
    // The configured key is honoured both in the editor and in the terminal.
    QString error;
    assert(ShortcutManager::instance().save({{"view.terminal", QKeySequence("Ctrl+T")},
        {ShortcutManager::navigationPrefixId, QKeySequence("F8")}}, &error));
    QTest::keyClick(terminal, Qt::Key_T, Qt::ControlModifier);
    assert(!panel->isVisible());
    QTest::keyClick(editor, Qt::Key_T, Qt::ControlModifier);
    assert(panel->isVisible() && terminal->hasFocus());
    QTest::keyClick(terminal, Qt::Key_F8);
    QTest::keyClick(terminal, Qt::Key_K);
    assert(editor->hasFocus() && panel->isVisible());
    panel->findChild<QToolButton*>("terminalClose")->click(); assert(!panel->isVisible());
    assert(ShortcutManager::instance().save({}, &error));
    toggle->trigger();
    // A failed exit leaves the output on screen, and Restart creates a fresh shell.
    panel->session()->write("exit 7\n");
    assert(waitFor([&] { return !panel->session()->isRunning() && terminal->screenText().contains("Process exited"); }));
    panel->findChild<QToolButton*>("terminalRestart")->click();
    assert(waitFor([&] { return panel->session()->processId() > 0; }));
    // Project changes restart visible and hidden shells in the actual new cwd.
    // Metacharacters in folder names must never be interpreted as shell input.
    const auto second = directory.filePath("project ' \" $() ; Ω");
    const auto third = directory.filePath("third project");
    assert(QDir().mkpath(second) && QDir().mkpath(third));
    auto checkDirectory = [&](const QString& expected, const QByteArray& marker) {
        assert(waitFor([&] { return panel->session()->processId() > 0; }));
        QByteArray output;
        const auto connection = QObject::connect(panel->session(), &TerminalSession::output,
            &window, [&](const QByteArray& bytes) { output += bytes; });
        // Encode the marker so echoed input cannot satisfy the assertion.
        QByteArray encoded;
        for (const auto byte : marker) encoded += "\\" + QByteArray::number(static_cast<unsigned char>(byte), 8).rightJustified(3, '0');
        panel->session()->write("printf '" + encoded + "\\n'; pwd\n");
        assert(waitFor([&] { return output.contains(marker + "\r\n" + expected.toUtf8() + "\r\n"); }));
        QObject::disconnect(connection);
    };
    auto previousPid = panel->session()->processId();
    window.openPaths({second});
    assert(waitFor([&] { return panel->session()->processId() > 0 && panel->session()->processId() != previousPid; }));
    assert(panel->isVisible()); checkDirectory(second, "SWITCHED");
    previousPid = panel->session()->processId();
    window.openPaths({second}); QApplication::processEvents();
    assert(panel->session()->processId() == previousPid);
    panel->hide(); editor->setFocus();
    window.openPaths({project}); window.openPaths({third});
    assert(waitFor([&] { return panel->session()->processId() > 0 && panel->session()->processId() != previousPid; }));
    assert(!panel->isVisible() && editor->hasFocus());
    checkDirectory(third, "LATEST");
    toggle->trigger(); assert(panel->isVisible());
    checkDirectory(third, "REOPENED");
    // Removing a root also updates the terminal and clears the explicit project.
    previousPid = panel->session()->processId();
    auto* explorer = window.findChild<ProjectExplorer*>(); assert(explorer);
    explorer->setRoots({}); explorer->rootsChanged({});
    assert(waitFor([&] { return panel->session()->processId() > 0 && panel->session()->processId() != previousPid; }));
    checkDirectory(QDir::homePath(), "REMOVED");
    panel->session()->write("exit 0\n");
    assert(waitFor([&] { return !panel->isVisible() && !panel->session(); }));
    assert(panelTabs->count() == 2 && editor->hasFocus());
    toggle->trigger();
    assert(waitFor([&] { return panel->session() && panel->session()->processId() > 0; }));
    assert(panel->isVisible() && panel->terminal()->hasFocus());
    const QPointer<TerminalSession> lastSession = panel->session();
    QTest::mouseClick(panel->findChild<QToolButton*>("terminalCloseSession"), Qt::LeftButton);
    assert(!panel->isVisible() && editor->hasFocus());
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    assert(lastSession.isNull());
    closeDiscard(window);
}

static void explorerTerminalTests(const QTemporaryDir& directory) {
    const auto project = directory.filePath("tree-terminal");
    const auto folder = project + "/sub & # % ; Ω";
    const auto filePath = folder + "/file.txt";
    const auto nextProject = directory.filePath("next terminal project");
    assert(QDir().mkpath(folder) && QDir().mkpath(nextProject));
    { QFile file(filePath); assert(file.open(QIODevice::WriteOnly)); }

    MainWindow window;
    window.resize(1200, 850);
    window.show();
    window.activateWindow();
    window.openPaths({project});
    auto* tree = window.findChild<ProjectExplorer*>();
    assert(tree);
    const auto findItem = [tree](const QString& path) {
        return tree->findItems(QFileInfo(path).fileName(), Qt::MatchExactly | Qt::MatchRecursive).value(0);
    };
    const auto choose = [&](const QString& path, const char* command) {
        assert(waitFor([&] { return findItem(path) && tree->visualItemRect(findItem(path)).isValid(); }));
        window.activateWindow();
        tree->setFocus();
        const auto position = tree->visualItemRect(findItem(path)).center();
        QTimer::singleShot(0, &window, [command] {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            assert(menu);
            const auto actions = menu->actions();
            const auto action = std::find_if(actions.begin(), actions.end(), [command](const QAction* item) {
                return item->text() == I18n::text(command);
            });
            assert(action != actions.end());
            QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(*action).center());
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse, position, tree->viewport()->mapToGlobal(position));
        QApplication::sendEvent(tree->viewport(), &event);
    };
    const auto checkDirectory = [&window](TerminalSession* session, const QString& expected) {
        QByteArray output;
        const auto connection = QObject::connect(session, &TerminalSession::output,
            &window, [&](const QByteArray& bytes) { output += bytes; });
        // Encode the marker so echoed input cannot match the expected output.
        session->write("printf '\\103\\127\\104\\n'; pwd\n");
        assert(waitFor([&] { return output.contains("CWD\r\n" + expected.toUtf8() + "\r\n"); }));
        QObject::disconnect(connection);
    };

    assert(waitFor([&] { return findItem(folder); }));
    findItem(folder)->setExpanded(true);
    QTextBrowser browser;
    QSignalSpy urls(&browser, &QTextBrowser::anchorClicked);
    QDesktopServices::setUrlHandler("file", &browser, "anchorClicked");
    choose(project, "Open in File Manager");
    choose(folder, "Open in File Manager");
    choose(filePath, "Open in File Manager");
    QDesktopServices::unsetUrlHandler("file");
    assert(urls.size() == 3);
    assert(urls.at(0).at(0).toUrl() == QUrl::fromLocalFile(project));
    assert(urls.at(1).at(0).toUrl() == QUrl::fromLocalFile(folder));
    assert(urls.at(2).at(0).toUrl() == QUrl::fromLocalFile(folder));

    assert(!window.findChild<TerminalPanel*>());
    choose(folder, "New Terminal Here");
    TerminalPanel* panel = nullptr;
    assert(waitFor([&] { panel = window.findChild<TerminalPanel*>(); return panel && panel->isVisible(); }));
    auto* tabs = panel->findChild<QTabWidget*>("terminalTabs");
    assert(tabs && waitFor([&] { return tabs->count() == 4; }) && !panel->session()->isRunning());
    auto* fromFolder = tabs->currentWidget();
    assert(fromFolder != panel->terminal() && window.focusWidget() == fromFolder);
    assert(tabs->tabText(tabs->currentIndex()) == "sub && # % ; Ω");
    assert(tabs->tabToolTip(tabs->currentIndex()) == QDir::toNativeSeparators(folder));
    const auto additionalRunningSession = [&](TerminalSession* except = nullptr) {
        for (auto* session : panel->findChildren<TerminalSession*>())
            if (session != panel->session() && session != except && session->processId() > 0) return session;
        return static_cast<TerminalSession*>(nullptr);
    };
    assert(waitFor([&] { return additionalRunningSession(); }));
    auto* folderSession = additionalRunningSession();
    const auto folderPid = folderSession->processId();
    checkDirectory(folderSession, folder);

    QTest::mouseClick(tabs->tabBar(), Qt::LeftButton, Qt::NoModifier,
                      tabs->tabBar()->tabRect(tabs->indexOf(panel->terminal())).center());
    assert(waitFor([&] { return panel->session()->processId() > 0; }));
    const auto primaryPid = panel->session()->processId();
    choose(filePath, "New Terminal Here");
    assert(waitFor([&] { return tabs->count() == 5 && additionalRunningSession(folderSession); }));
    auto* fromFile = tabs->currentWidget();
    auto* fileSession = additionalRunningSession(folderSession);
    checkDirectory(fileSession, folder);
    assert(panel->session()->processId() == primaryPid && folderSession->processId() == folderPid);
    auto* toggle = window.findChild<QAction*>("view.terminal");
    toggle->trigger();
    assert(!panel->isVisible());
    const auto filePid = fileSession->processId();
    toggle->trigger();
    assert(panel->isVisible() && tabs->currentWidget() == fromFile && fileSession->processId() == filePid);
    assert(window.focusWidget() == fromFile);

    window.openPaths({nextProject});
    assert(waitFor([&] { return panel->session()->processId() > 0 && panel->session()->processId() != primaryPid; }));
    assert(folderSession->processId() == folderPid && fileSession->processId() == filePid);
    checkDirectory(panel->session(), nextProject);
    auto* restart = panel->findChild<QToolButton*>("terminalRestart");
    assert(restart && restart->isEnabled());
    QTest::mouseClick(restart, Qt::LeftButton);
    assert(waitFor([&] { return fileSession->processId() > 0 && fileSession->processId() != filePid; }));
    checkDirectory(fileSession, folder);

    auto* close = panel->findChild<QToolButton*>("terminalCloseSession");
    assert(close && close->isVisible());
    const QPointer<TerminalSession> closed = fileSession;
    QTest::mouseClick(close, Qt::LeftButton);
    assert(tabs->count() == 4 && folderSession->processId() == folderPid);
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    assert(closed.isNull());
    assert(tabs->currentWidget() == fromFolder && window.focusWidget() == fromFolder);
    checkDirectory(folderSession, folder);
    closeDiscard(window);
    assert(waitFor([&] { return !folderSession->isRunning() && !panel->session()->isRunning(); }));
}

#include "LspWindowTests.hpp"
#include "DebugWindowTests.hpp"

int main(int argc,char**argv) {
    QTemporaryDir directory; assert(directory.isValid());
    qputenv("XDG_CONFIG_HOME",directory.path().toUtf8());
    qputenv("XDG_DATA_HOME",directory.filePath("data").toUtf8());
    qputenv("SHELL", "/bin/sh"); // Do not source the user's shell configuration or write its history in tests.
    FileOpenApplication app(argc,argv); app.setOrganizationName("TurtleCodeTests"); app.setApplicationName("WindowTests");
    app.setQuitOnLastWindowClosed(false);
    QSettings().setValue("lsp/enabled",false); QSettings().setValue("lsp/autoCompletion",false);
    LanguageRegistry::setEnabled("cpp",false);
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == "--markdown-reader") {
        LanguageRegistry::setEnabled("markdown", false);
        markdownReaderTests(directory);
        return 0;
    }
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--debug-native"){debugNativeWindowTests();return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--debug"){debugWindowTests(directory);debugValueHoverTests();return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--lsp"){lspWindowTests(directory);symbolSearchWindowTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--terminal"){
        terminalWindowTests(directory);
        if (qEnvironmentVariableIsEmpty("TURTLE_CODE_TERMINAL_SCREENSHOT")) explorerTerminalTests(directory);
        return 0;
    }
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--git"){gitWindowTests(directory);return 0;}
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == "--project-scale") {
        projectScaleWindowTests(directory);
        explorerRevealTests(directory);
        explorerFolderSearchTests(directory);
        explorerKeyboardTests(directory);
        explorerHeaderTests(directory);
        explorerFileTransferTests(directory);
        explorerRemovalTests(directory);
        explorerCompactFolderTests(directory);
        return 0;
    }
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--vim-insert"){vimInsertWindowTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--vim-stage11"){vimStage11WindowTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--vim-workspace"){vimWorkspaceTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--vim"){vimWindowTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--commands"){commandPaletteTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--formatting"){formattingTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--memory-workload") return memoryWorkload(argc,argv);
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--external-files"){externalFileTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--safety"){safetyTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--file-preview"){filePreviewTests(directory);return 0;}
    if(argc>1 && QString::fromLocal8Bit(argv[1])=="--startup-projects"){
        newFileTests(directory);
        fileOpenRequestTests(app, directory);
        startupProjectTests(directory);
        return 0;
    }
    if (argc>1 && QString::fromLocal8Bit(argv[1])=="--russian-ui") {
        assert(I18n::saveLanguage("ru")); assert(I18n::initialize());
        QSettings().setValue("appearance/theme","tokyo-night");
        ThemeManager::instance().initialize();
        MainWindow window; window.show();
        auto* minimap=window.findChild<QAction*>("view.minimap");
        assert(minimap && minimap->isChecked() && minimap->text()==QString::fromUtf8("Мини-карта"));
        const auto mapPath=directory.filePath("minimap.txt");
        { QFile file(mapPath); assert(file.open(QIODevice::WriteOnly)); file.write("sample\n"); }
        window.openPaths({mapPath});
        auto* editor=window.findChild<EditorWidget*>();
        assert(editor && editor->miniMapEnabled());
        minimap->trigger();
        assert(!editor->miniMapEnabled() && !QSettings().value("editor/minimap",true).toBool());
        {
            MainWindow second;
            auto* secondAction=second.findChild<QAction*>("view.minimap");
            assert(secondAction && !secondAction->isChecked());
            second.openPaths({mapPath});
            assert(!second.findChild<EditorWidget*>()->miniMapEnabled());
            secondAction->trigger();
            assert(editor->miniMapEnabled() && minimap->isChecked());
        }
        assert(window.menuBar()->actions().front()->text()==QString::fromUtf8("&Файл"));
        auto* openSettings=window.findChild<QAction*>("settings.open");
        assert(openSettings && openSettings->text()==QString::fromUtf8("Настройки…"));
        QMenu* settingsMenu=nullptr;
        for(auto* action:window.menuBar()->actions())
            if(action->text()==QString::fromUtf8("&Настройки")) settingsMenu=action->menu();
        assert(settingsMenu && settingsMenu->actions()==QList<QAction*>{openSettings});
        auto* languageAction=window.findChild<QAction*>("settings.interfaceLanguage");
        auto* shortcutsAction=window.findChild<QAction*>("settings.shortcuts");
        auto* lspAction=window.findChild<QAction*>("settings.lsp");
        assert(languageAction && shortcutsAction && lspAction);
        const auto activeSettings=[](const char* section) {
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            assert(dialog && dialog->objectName()=="applicationSettings");
            assert(dialog->windowTitle()==QString::fromUtf8("Настройки"));
            auto* sections=dialog->findChild<QListWidget*>("settingsSections");
            assert(sections && sections->count()==6 && sections->currentItem()->data(Qt::UserRole).toString()==section);
            return dialog;
        };
        QTimer::singleShot(0,[&] {
            auto* dialog=activeSettings("appearance");
            auto* combo=dialog->findChild<QComboBox*>("interfaceLanguage");
            assert(combo && combo->isVisible() && combo->currentData().toString()=="ru");
            auto* buttons=dialog->findChild<QDialogButtonBox*>();
            auto save=buttons->button(QDialogButtonBox::Save)->text(); save.remove('&');
            assert(save==QString::fromUtf8("Сохранить"));
            if(qEnvironmentVariableIsSet("TURTLE_CODE_BACKGROUND_PREVIEW"))
                dialog->grab().save(qEnvironmentVariable("TURTLE_CODE_BACKGROUND_PREVIEW")+".appearance.png");
            dialog->reject();
        });
        languageAction->trigger();
        QTimer::singleShot(0,[&] {
            auto* dialog=activeSettings("shortcuts");
            auto* table=dialog->findChild<QTableWidget*>("shortcutSettingsTable");
            assert(table && table->isVisible());
            assert(table->item(0,0)->text()==QString::fromUtf8("Файл"));
            assert(table->item(0,1)->text()==QString::fromUtf8("Открыть файл"));
            assert(table->item(0,2)->text().contains('O'));
            dialog->reject();
        });
        shortcutsAction->trigger();
        QTimer::singleShot(0,[&] {
            auto* dialog=activeSettings("languages");
            auto* tabs=dialog->findChild<QTabWidget*>("languageSettingsTabs");
            auto* serverLanguages=dialog->findChild<QListWidget*>("lspLanguages");
            assert(tabs && tabs->currentIndex()==1 && serverLanguages && serverLanguages->isVisible());
            if(qEnvironmentVariableIsSet("TURTLE_CODE_BACKGROUND_PREVIEW"))
                dialog->grab().save(qEnvironmentVariable("TURTLE_CODE_BACKGROUND_PREVIEW")+".servers.png");
            serverLanguages->setFocus();
            QTest::keyClick(serverLanguages,Qt::Key_Escape);
            assert(!dialog->isVisible());
        });
        lspAction->trigger();
        QTimer::singleShot(0,[&] {
            auto* dialog=activeSettings("languages");
            assert(dialog->findChild<QTabWidget*>("languageSettingsTabs")->currentIndex()==1);
            auto* sections=dialog->findChild<QListWidget*>("settingsSections");
            sections->setCurrentRow(0);
            auto* completion=dialog->findChild<QCheckBox*>("lspAutoCompletion");
            assert(completion && completion->isVisible() && completion->text()==QString::fromUtf8("Автоматически показывать подсказки при вводе"));
            completion->setChecked(false);
            sections->setCurrentRow(4);
            dialog->findChild<QCheckBox*>("settingsShowHidden")->setChecked(true);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });
        openSettings->trigger();
        assert(QSettings().value("interface/settingsSection").toString()=="files");
        assert(!QSettings().value("lsp/autoCompletion",true).toBool());
        assert(QSettings().value("view/showHidden").toBool());
        assert(window.findChild<QAction*>("view.hidden")->isChecked());
        closeDiscard(window); return 0;
    }

    auto write=[&](const QString& name) {
        const auto path=directory.filePath(name); QFile file(path); assert(file.open(QIODevice::WriteOnly));
        assert(file.write("int value = 1;\n")>0); return path;
    };
    {
        const auto project=directory.filePath("editorconfig-project");assert(QDir().mkpath(project));
        {QFile config(project+"/.editorconfig");assert(config.open(QIODevice::WriteOnly));
         config.write("root=true\n[*]\nindent_style=space\nindent_size=2\nend_of_line=lf\ntrim_trailing_whitespace=true\ninsert_final_newline=true\n");}
        const auto path=project+"/sample.txt";const QByteArray original="x  \r\ny\t";
        {QFile file(path);assert(file.open(QIODevice::WriteOnly));file.write(original);}
        MainWindow window;window.show();window.activateWindow();window.openPaths({path});
        auto* editor=window.findChild<EditorWidget*>();assert(editor);
        assert(waitFor([&]{return !editor->isBusy();}));
        editor->setFocus();QApplication::processEvents();
        QTest::keyClick(editor,Qt::Key_S,Qt::ControlModifier);
        assert(waitFor([&]{QFile file(path);return !editor->isBusy() && file.open(QIODevice::ReadOnly) && file.readAll()=="x\ny\n";}));
        assert(editor->document()->buffer().text()=="x\ny\n" && !editor->isModified());
        editor->documentUndo();assert(waitFor([&]{return !editor->isBusy();}));
        assert(editor->document()->buffer().text()==original.toStdString() && editor->isModified());
        closeDiscard(window);
    }
    {
        MainWindow window;window.resize(1100,720);window.show();window.activateWindow();
        window.openPaths({write("sidebar.cpp")});
        auto* editor=window.findChild<EditorWidget*>();assert(editor);
        assert(waitFor([&]{return !editor->isBusy();}));
        auto* stack=window.findChild<QStackedWidget*>("sidebarStack");assert(stack);
        auto* sidebar=stack->parentWidget();
        auto* bar=window.findChild<QWidget*>("activityBar");assert(bar);
        auto* splitter=window.findChild<QSplitter*>("workspaceSplitter");assert(splitter);
        editor->setFocus();QApplication::processEvents();
        const int expanded=splitter->widget(1)->width();
        QTest::keyClick(&window,Qt::Key_B,Qt::ControlModifier);QApplication::processEvents();
        assert(sidebar->isHidden() && bar->isVisible());
        assert(splitter->widget(1)->width()>expanded);
        QTest::keyClick(&window,Qt::Key_B,Qt::ControlModifier);QApplication::processEvents();
        assert(sidebar->isVisible() && stack->currentIndex()==0);
        const QStringList buttons{"explorerActivity","searchActivity","gitActivity","debugActivity"};
        for(int i=0;i<buttons.size();++i) {
            // Begin hidden, then reopen each page using its permanent icon.
            if(!sidebar->isHidden())window.findChild<QAction*>("view.explorer")->trigger();
            auto* button=window.findChild<QToolButton*>(buttons[i]);assert(button);
            QTest::mouseClick(button,Qt::LeftButton);QApplication::processEvents();
            assert(sidebar->isVisible() && stack->currentIndex()==i && button->isChecked());
            QTest::mouseClick(button,Qt::LeftButton);QApplication::processEvents();
            assert(sidebar->isHidden() && bar->isVisible() && !button->isChecked());
            // Ctrl+B restores the last page, including Search/Git/Debug.
            QTest::keyClick(&window,Qt::Key_B,Qt::ControlModifier);QApplication::processEvents();
            assert(sidebar->isVisible() && stack->currentIndex()==i && button->isChecked());
        }
        QTest::mouseClick(window.findChild<QToolButton*>("explorerActivity"),Qt::LeftButton);
        assert(sidebar->isVisible() && stack->currentIndex()==0);
        assert(!editor->isModified());closeDiscard(window);
    }
    const auto cpp=write("test.cpp"), text=write("test.txt");
    {
        assert(QDir().mkpath(directory.filePath("quick-project")));
        assert(QDir().mkpath(directory.filePath("quick-project-other")));
        assert(QDir().mkpath(directory.filePath("quick-second")));
        const auto inside=write("quick-project/inside.txt");
        const auto indexed=write("quick-project/indexed.txt");
        const auto outside=write("quick-project-other/outside-only-Ω.txt");
        const auto second=write("quick-second/second.txt");
        QSettings().setValue("editor/recentFiles",QStringList{outside,inside,second});
        const auto checkQuickOpen=[&](MainWindow& window, QStringList expected) {
            QAction* action=nullptr;
            for (auto* candidate:window.findChildren<QAction*>())
                if (candidate->text()==QStringLiteral("Quick Open...")) action=candidate;
            assert(action);
            bool checked=false;
            QTimer::singleShot(0,[&] {
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()); assert(dialog);
                auto* input=dialog->findChild<QLineEdit*>();
                auto* results=dialog->findChild<QListWidget*>(); assert(input && results);
                assert(waitFor([&] { return results->property("indexing").isValid() && !results->property("indexing").toBool(); }));
                QStringList actual;
                for (int i=0;i<results->count();++i) actual.push_back(results->item(i)->data(Qt::UserRole).toString());
                actual.sort(); expected.sort(); assert(actual==expected);
                // Use a unique character: fuzzy matching absolute paths must not
                // accidentally match the randomized temporary-directory suffix.
                input->setText(QString::fromUtf8("Ω"));
                assert(results->count()==0);
                checked=true; dialog->reject();
            });
            action->trigger(); assert(checked);
        };
        MainWindow window; window.show();
        // With no project, quick open only lists open files.
        checkQuickOpen(window,{});
        window.openPaths({inside});
        assert(waitFor([&] {
            const auto editors=window.findChildren<EditorWidget*>();
            return editors.size()==1 && !editors.front()->isBusy();
        }));
        checkQuickOpen(window,{inside});
        window.openPaths({directory.filePath("quick-project"),directory.filePath("quick-second"),outside});
        assert(waitFor([&] {
            const auto editors=window.findChildren<EditorWidget*>();
            return editors.size()==2 && std::none_of(editors.begin(),editors.end(),[](auto* editor) { return editor->isBusy(); });
        }));
        // Even open and recent files outside the workspace must stay out of results.
        checkQuickOpen(window,{inside,indexed});
        window.openPaths({directory.filePath("quick-second")});
        checkQuickOpen(window,{second});
    }
    {
        MainWindow window;
        auto* explorer=window.findChild<ProjectExplorer*>();
        assert(explorer && explorer->roots().isEmpty() && explorer->topLevelItemCount() == 0);
        window.show(); closeDiscard(window);
    }
    {
        assert(QDir().mkpath(directory.filePath("nested")));
        ProjectExplorer explorer; explorer.setRoots({directory.path()});
        assert(explorer.topLevelItemCount()==1 && explorer.topLevelItem(0)->isExpanded());
        assert(waitFor([&] {
            const auto* root=explorer.topLevelItem(0);
            for (int i=0;i<root->childCount();++i) if (root->child(i)->data(0,Qt::UserRole).toString()==cpp) return true;
            return false;
        }));
        const auto* root=explorer.topLevelItem(0);
        for (int i=0;i<root->childCount();++i)
            if (root->child(i)->data(0,Qt::UserRole).toString()==directory.filePath("nested")) assert(!root->child(i)->isExpanded());
        QTemporaryDir second; assert(second.isValid());
        explorer.setRoots({directory.path(), second.path()}); assert(explorer.topLevelItemCount()==1 && explorer.roots()==QStringList{directory.path()});
        explorer.setRoots({second.path()}); assert(explorer.topLevelItemCount()==1 && explorer.topLevelItem(0)->isExpanded());
    }
    {
        MainWindow window; window.show(); window.openPaths({cpp,text});
        assert(waitFor([&] {
            const auto editors=window.findChildren<EditorWidget*>();
            if (editors.size()!=2) return false;
            for (auto* editor:editors) if (editor->isBusy()) return false;
            return true;
        }));
        auto* client=window.findChild<LspClient*>(); assert(client);
        // Force an allocated diagnostic collection. The original destructor freed
        // it before child editor destruction emitted the diagnostic-clear signal.
        client->diagnostics(cpp,QJsonArray{QJsonObject{{"message","test"},
            {"range",QJsonObject{{"start",QJsonObject{{"line",0},{"character",0}}},{"end",QJsonObject{{"line",0},{"character",3}}}}}}});
        closeDiscard(window);
    }
    QApplication::processEvents();
    {
        MainWindow window; window.show(); window.openPaths({cpp,text});
        // Close while file-loading callbacks are still queued.
        closeDiscard(window);
    }
    QApplication::processEvents();
    {
        const auto other=write("other.cpp");
        QSettings settings;
        settings.setValue("lsp/enabled",true);
        settings.setValue("lsp/clangd/command",QStandardPaths::findExecutable("python3"));
        settings.setValue("lsp/clangd/arguments",QString("\"%1\" --rename-other \"%2\"").arg(QString::fromUtf8(LSP_FAKE_SERVER),other));
        MainWindow window; window.show(); window.openPaths({cpp});
        auto* client=window.findChild<LspClient*>(); assert(client);
        assert(waitFor([&] {
            const auto editors=window.findChildren<EditorWidget*>();
            return editors.size()==1 && !editors.first()->isBusy() && client->ready();
        }));
        auto* source=window.findChild<EditorWidget*>(); assert(source);
        assert(waitFor([&] { return source->semanticTokenCount()>0; }));
        source->setNavigationPosition(1,5); source->setFocus(); window.activateWindow();
        QTest::qWait(30);
        int mode=0; bool canceled=false,staleRejected=false; QPointer<EditorWidget> target;
        QTimer responder;
        QObject::connect(&responder,&QTimer::timeout,[&] {
            auto* modal=QApplication::activeModalWidget(); if (!modal) return;
            if (auto* input=qobject_cast<QInputDialog*>(modal)) {
                if (mode==1) { canceled=true; input->reject(); }
                else { input->setTextValue("renamed_value"); input->accept(); }
            } else if (auto* message=qobject_cast<QMessageBox*>(modal)) {
                if (mode==2 && message->windowTitle()=="Rename not applied") { staleRejected=true; message->accept(); }
                else qFatal("Unexpected rename error: %s",qPrintable(message->text()));
            } else if (auto* dialog=qobject_cast<QDialog*>(modal); dialog && dialog->findChild<QTreeWidget*>()) {
                if (mode==2) { assert(target); target->applyWorkspaceEdits({EditChange{0,"","// concurrent edit\n"}}); }
                dialog->accept();
            }
        });
        responder.start(10);
        QTest::keyClick(source,Qt::Key_F2);
        assert(waitFor([&] { return source->document()->buffer().text()=="int renamed_value = 1;\n"; }));
        for (auto* editor:window.findChildren<EditorWidget*>()) if (editor->filePath()==other) target=editor;
        assert(target && target->document()->buffer().text()=="int renamed_value = 1;\n");
        assert(source->isModified() && target->isModified());
        for (const auto& path:{cpp,other}) { QFile file(path); assert(file.open(QIODevice::ReadOnly)); assert(file.readAll()=="int value = 1;\n"); }
        QAction* saveAll=nullptr;
        for (auto* action:window.findChildren<QAction*>()) if (action->text().startsWith("Save All")) saveAll=action;
        assert(saveAll && saveAll->shortcut()==QKeySequence("Ctrl+Alt+S"));
        saveAll->trigger();
        assert(waitFor([&] { return !source->isBusy() && !target->isBusy() && !source->isModified() && !target->isModified(); }));
        for (const auto& path:{cpp,other}) { QFile file(path); assert(file.open(QIODevice::ReadOnly)); assert(file.readAll()=="int renamed_value = 1;\n"); }
        QTest::keyClick(source,Qt::Key_Z,Qt::ControlModifier);
        QTest::keyClick(target,Qt::Key_Z,Qt::ControlModifier);
        assert(source->document()->buffer().text()=="int value = 1;\n");
        assert(target->document()->buffer().text()=="int value = 1;\n");
        QAction* renameAction=nullptr;
        for (auto* action:window.findChildren<QAction*>()) if (action->text().startsWith("Rename symbol")) renameAction=action;
        assert(renameAction);
        mode=1; source->setNavigationPosition(1,5); source->setFocus();
        renameAction->trigger(); assert(waitFor([&] { return canceled; }));
        assert(source->document()->buffer().text()=="int value = 1;\n");
        mode=2; source->setFocus(); renameAction->trigger();
        assert(waitFor([&] { return staleRejected; }));
        assert(source->document()->buffer().text()=="int value = 1;\n");
        assert(target->document()->buffer().text()=="// concurrent edit\nint value = 1;\n");
        responder.stop();
        auto* lspSettings=window.findChild<QAction*>("settings.lsp");
        assert(lspSettings);
        for(bool enabled:{false,true}) {
            QTimer::singleShot(0,[&,enabled] {
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()); assert(dialog);
                auto* toggle=dialog->findChild<QCheckBox*>("semanticHighlighting"); assert(toggle);
                toggle->setChecked(enabled);
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            });
            lspSettings->trigger();
            assert(QSettings().value("lsp/semanticHighlighting").toBool()==enabled);
            if(!enabled) for(auto* editor:window.findChildren<EditorWidget*>()) assert(editor->semanticTokenCount()==0);
            else assert(waitFor([&] {
                for(auto* editor:window.findChildren<EditorWidget*>()) if(editor->semanticTokenCount()>0) return true;
                return false;
            }));
        }
        closeDiscard(window);
    }
    {
        const auto largePath=directory.filePath("adaptive.cpp");
        QByteArray content; while(content.size()<3*1024*1024) content+="int value = 1;\n";
        { QFile file(largePath); assert(file.open(QIODevice::WriteOnly)); assert(file.write(content)==content.size()); }
        for(bool ranged:{false,true}) {
            QSettings settings; settings.setValue("lsp/enabled",true); settings.setValue("lsp/semanticHighlighting",true);
            settings.setValue("lsp/clangd/command",QStandardPaths::findExecutable("python3"));
            settings.setValue("lsp/clangd/arguments",QString("\"%1\" --compact-hover %2").arg(QString::fromUtf8(LSP_FAKE_SERVER),ranged?"--semantic-range":""));
            MainWindow window; window.show(); window.openPaths({largePath});
            auto* client=window.findChild<LspClient*>(); assert(client);
            assert(waitFor([&]{auto* editor=window.findChild<EditorWidget*>();return editor && !editor->isBusy() && client->ready();}));
            auto* editor=window.findChild<EditorWidget*>(); assert(editor->lspEligible());
            if(ranged) {
                assert(waitFor([&]{return editor->semanticTokenCount()>0;}));
                editor->verticalScrollBar()->setValue(50000);
                const bool scrolled=waitFor([&]{return editor->semanticTokenCount()>0 && editor->semanticSnapshot().contains(50000);});
                if(!scrolled) qDebug()<<"adaptive debug"<<editor->verticalScrollBar()->value()<<editor->semanticTokenCount()<<editor->property("semanticPending")
                    <<editor->property("semanticAppliedWindow")<<editor->property("semanticPendingWindow")<<editor->property("semanticLimitedNotice")<<editor->property("semanticLatencyMs")<<editor->lspPolicy().remainingPause(QDateTime::currentMSecsSinceEpoch())<<client->log();
                assert(scrolled);
                for(auto line:editor->semanticSnapshot().keys()) assert(line>=49920 && line<50250);
            } else {
                QTest::qWait(400); assert(editor->semanticTokenCount()==0);
            }
            bool counted=false;
            client->hover(largePath,0,0,[&](QJsonValue result) {
                const auto methods=result.toObject().value("semanticMethods").toArray();
                if(ranged) { assert(!methods.isEmpty()); for(const auto& method:methods) assert(method.toString()=="textDocument/semanticTokens/range"); }
                else assert(methods.isEmpty());
                counted=true;
            });
            assert(waitFor([&]{return counted;}));
            QAction* definition=nullptr;
            for(auto* action:window.findChildren<QAction*>()) if(action->text()=="Go to Definition") definition=action;
            assert(definition); editor->setNavigationPosition(1,1); definition->trigger();
            assert(waitFor([&]{return editor->lspPosition().x()==1;}));
            closeDiscard(window);
        }
    }
    {
        const auto deferred=directory.filePath("manual-large.cpp");
        QByteArray content="/*\n"; const QByteArray padding="large document padding line\n";
        while(content.size()<17*1024*1024) content+=padding;
        content+="*/\nint value = 1;\n";
        { QFile file(deferred); assert(file.open(QIODevice::WriteOnly)); assert(file.write(content)==content.size()); }
        QSettings().setValue("lsp/clangd/arguments",QString("\"%1\" --compact-hover").arg(QString::fromUtf8(LSP_FAKE_SERVER)));
        MainWindow window; window.show(); window.openPaths({deferred});
        auto* client=window.findChild<LspClient*>(); assert(client);
        assert(waitFor([&]{auto* editor=window.findChild<EditorWidget*>();return editor && !editor->isBusy();}));
        assert(client->documentVersion(deferred)==0 && !client->ready());
        auto* editor=window.findChild<EditorWidget*>(); assert(editor->lspEligible() && !editor->lspAutomaticEligible());
        QAction* definition=nullptr;
        for(auto* action:window.findChildren<QAction*>()) if(action->text()=="Go to Definition") definition=action;
        assert(definition); definition->trigger();
        assert(waitFor([&]{return client->ready() && editor->lspPosition().x()==1;}));
        closeDiscard(window);
    }

    {
        QSettings().setValue("lsp/enabled",false);
        const auto path=directory.filePath("chunked.txt");
        QByteArray original="\xEF\xBB\xBF";
        const QByteArray line=QString::fromUtf8("строка 😀\r\n").toUtf8();
        while(original.size()<5*1024*1024)original+=line;
        {QFile file(path);assert(file.open(QIODevice::WriteOnly));assert(file.write(original)==original.size());}
        MainWindow window;window.show();window.openPaths({path});
        assert(waitFor([&]{auto* editor=window.findChild<EditorWidget*>();return editor && !editor->isBusy();}));
        auto* editor=window.findChild<EditorWidget*>();assert(editor->document()->buffer().isFileBacked());
        const auto location=static_cast<std::size_t>(original.size()-line.size());
        const auto replacement=QString::fromUtf8("изменено 😀\r\n").toUtf8().toStdString();
        editor->applyWorkspaceEdits({EditChange{location,line.toStdString(),replacement}});
        auto snapshot=editor->snapshotBuffer();assert(snapshot.isFileBacked());
        QAction* saveAll=nullptr;
        for(auto* action:window.findChildren<QAction*>())if(action->text().startsWith("Save All"))saveAll=action;
        assert(saveAll);saveAll->trigger();
        assert(waitFor([&]{return !editor->isBusy() && !editor->isModified();}));
        {QFile file(path);assert(file.open(QIODevice::ReadOnly));const auto saved=file.readAll();
            assert(saved==original.left(location)+QByteArray::fromStdString(replacement));}
        assert(snapshot.slice(location,replacement.size())==replacement);
        assert(editor->document()->buffer().isFileBacked());
        QTest::keyClick(editor,Qt::Key_Z,Qt::ControlModifier);
        assert(editor->document()->buffer().slice(location,line.size())==line.toStdString());
        QTest::keyClick(editor,Qt::Key_Y,Qt::ControlModifier);
        assert(editor->document()->buffer().slice(location,replacement.size())==replacement);
        // Undo twice ends at the on-disk saved revision, allowing normal close.
        QTest::keyClick(editor,Qt::Key_Z,Qt::ControlModifier);saveAll->trigger();
        assert(waitFor([&]{return !editor->isBusy() && !editor->isModified();}));
        closeDiscard(window);
    }

    {
        MainWindow window;window.show();
        const auto third=directory.filePath("third.txt");
        { QFile file(third); assert(file.open(QIODevice::WriteOnly)); assert(file.write(QByteArray("example text\n").repeated(160))>0); }
        window.openPaths({cpp,text,third});
        auto* tabs=window.findChild<QTabWidget*>();assert(tabs && tabs->count()==3);
        assert(waitFor([&]{for(auto* editor:window.findChildren<EditorWidget*>())if(editor->isBusy())return false;return true;}));
        auto* header=window.findChild<QWidget*>("editorPaneHeader");
        auto* title=header->findChild<QToolButton*>("editorPaneTitle");
        const auto checkHeader=[&]{
            QApplication::processEvents();
            assert(!tabs->tabBar()->isVisible());
            assert(header->isVisible()==(tabs->count()>0));
            if(auto* editor=qobject_cast<EditorWidget*>(tabs->currentWidget())) {
                auto path=editor->filePath();
                if (path.isEmpty() && editor->isBusy()) path=editor->property("openingPath").toString();
                assert(title->text()==QFileInfo(path).fileName());
                assert(title->toolTip()==path);
                assert(header->geometry().bottom()+1==tabs->geometry().top());
            }
        };
        checkHeader();
        auto* initial=qobject_cast<EditorWidget*>(tabs->currentWidget());
        assert(initial && initial->filePath()==third);
        const auto viewportGeometry=initial->viewport()->geometry();
        const auto editorGeometry=tabs->geometry();
        auto* scroll=initial->verticalScrollBar();
        assert(scroll->maximum()>1);
        scroll->setValue(scroll->maximum()/2);
        const int scrollPosition=scroll->value();
        QTest::keyPress(initial,Qt::Key_Tab,Qt::ControlModifier);
        auto* popup=window.findChild<QFrame*>("openFileSwitcher");
        auto* list=window.findChild<QListWidget*>("openFileSwitchList");
        assert(popup && popup->isVisible() && list && list->count()==3 && list->currentRow()==1);
        assert(popup->findChildren<QLabel*>().isEmpty());
        for(int row=0;row<list->count();++row) {
            assert(!list->item(row)->text().contains('\n') && !list->item(row)->text().contains('/') && list->item(row)->toolTip().isEmpty());
            assert(!list->item(row)->icon().isNull());
        }
        QApplication::processEvents();
        assert(tabs->currentWidget()==initial && popup->parentWidget()==tabs->parentWidget());
        assert(tabs->geometry()==editorGeometry && initial->viewport()->geometry()==viewportGeometry);
        assert(scroll->value()==scrollPosition);
        assert(editorGeometry.contains(popup->geometry()));
        assert(std::abs(popup->geometry().center().x()-editorGeometry.center().x())<=1);
        if(qEnvironmentVariableIsSet("TURTLE_CODE_BACKGROUND_PREVIEW"))
            window.grab().save(qEnvironmentVariable("TURTLE_CODE_BACKGROUND_PREVIEW")+".switcher.png");
        QTest::keyPress(list,Qt::Key_Tab,Qt::ControlModifier);assert(list->currentRow()==2);
        QTest::keyRelease(list,Qt::Key_Control);
        assert(!popup->isVisible() && tabs->currentWidget()!=initial);checkHeader();
        auto* selected=tabs->currentWidget();
        QTest::keyPress(selected,Qt::Key_Backtab,Qt::ControlModifier|Qt::ShiftModifier);
        assert(popup->isVisible() && list->currentRow()==2);
        QTest::keyClick(list,Qt::Key_Escape);
        assert(!popup->isVisible() && tabs->currentWidget()==selected);
        QTest::keyPress(selected,Qt::Key_Tab,Qt::ControlModifier);
        QTest::keyClick(list->viewport(),Qt::Key_Return);
        assert(!popup->isVisible() && tabs->currentWidget()==initial);checkHeader();
        const auto contextAction=[&](const QString& name) {
            QApplication::processEvents();
            QTimer::singleShot(0,[&]{
                auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());assert(menu && menu->objectName()=="editorPaneMenu");
                QAction* action=nullptr;for(auto* candidate:menu->actions())if(candidate->objectName()==name)action=candidate;
                assert(action);menu->setActiveAction(action);QTest::keyClick(menu,Qt::Key_Return);
            });
            header->findChild<QToolButton*>("editorPaneActions")->click();
        };
        contextAction("closeCurrentTab");assert(tabs->count()==2);checkHeader();
        auto* editor=qobject_cast<EditorWidget*>(tabs->currentWidget());assert(editor);
        QTest::keyClick(editor,Qt::Key_X);assert(editor->isModified());
        // Rejecting Close All must leave every document open.
        QTimer reject;reject.setInterval(1);QObject::connect(&reject,&QTimer::timeout,[&]{
            if(auto* message=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))message->button(QMessageBox::Cancel)->click();
        });reject.start();contextAction("closeAllTabs");reject.stop();
        assert(tabs->count()==2);checkHeader();
        QTimer confirm;confirm.setInterval(1);QObject::connect(&confirm,&QTimer::timeout,[&]{
            if(auto* message=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))message->button(QMessageBox::Discard)->click();
        });confirm.start();contextAction("closeAllTabs");confirm.stop();assert(tabs->count()==0);checkHeader();
        QTest::keyPress(&window,Qt::Key_Tab,Qt::ControlModifier);
        assert(!popup->isVisible());
        QTest::keyRelease(&window,Qt::Key_Control);
        window.openPaths({text});assert(tabs->count()==1);checkHeader();
        assert(waitFor([&]{return !qobject_cast<EditorWidget*>(tabs->currentWidget())->isBusy();}));
        window.activateWindow();tabs->currentWidget()->setFocus();QApplication::processEvents();
        QTest::keyPress(tabs->currentWidget(),Qt::Key_Tab,Qt::ControlModifier);
        assert(popup->isVisible() && list->count()==1 && list->currentRow()==0);
        QTest::keyRelease(list,Qt::Key_Control);assert(!popup->isVisible());checkHeader();
        QTest::keyPress(tabs->currentWidget(),Qt::Key_Tab,Qt::ControlModifier);
        assert(popup->isVisible());
        window.hide();
        QTest::keyRelease(&window,Qt::Key_Control);
        window.show();
        assert(popup->isHidden());
        checkHeader();closeDiscard(window);
    }

    {
        QSettings().setValue("appearance/theme","tokyo-night");
        ThemeManager::instance().initialize();
        MainWindow window;window.show();QAction* settingsAction=nullptr;
        MainWindow other;other.show();
        window.openPaths({text});other.openPaths({text});
        auto* editor=window.findChild<EditorWidget*>();auto* otherEditor=other.findChild<EditorWidget*>();
        assert(editor && otherEditor && waitFor([&]{return !editor->isBusy() && !otherEditor->isBusy();}));
        window.findChild<QAction*>("view.terminal")->trigger();
        other.findChild<QAction*>("view.terminal")->trigger();
        const auto original=editor->document()->buffer().text();const auto revision=editor->lspRevision();
        const auto family=QFontInfo(QFontDatabase::systemFont(QFontDatabase::FixedFont)).family();
        settingsAction=window.findChild<QAction*>("settings.interfaceLanguage");
        assert(settingsAction);QTimer::singleShot(0,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());assert(dialog);
            auto* memory=dialog->findChild<QSpinBox*>("historyMemoryMiB");auto* disk=dialog->findChild<QSpinBox*>("historyDiskMiB");auto* spill=dialog->findChild<QCheckBox*>("historySpillToDisk");
            assert(memory && disk && spill && spill->isChecked());memory->setValue(8);disk->setValue(16);spill->setChecked(false);assert(!disk->isEnabled());spill->setChecked(true);
            for(const auto& name:{"tree","editor","terminal"}) {
                auto* combo=dialog->findChild<QFontComboBox*>(QString(name)+"FontFamily");assert(combo);
                combo->setCurrentFont(QFont(family));
            }
            auto* treeSize=dialog->findChild<QSpinBox*>("treeFontSize");
            QStyleOptionSpinBox spinOption; spinOption.initFrom(treeSize); spinOption.rect=treeSize->rect();
            treeSize->setValue(18);
            const auto up=treeSize->style()->subControlRect(QStyle::CC_SpinBox,&spinOption,QStyle::SC_SpinBoxUp,treeSize);
            const auto down=treeSize->style()->subControlRect(QStyle::CC_SpinBox,&spinOption,QStyle::SC_SpinBoxDown,treeSize);
            QTest::mouseClick(treeSize,Qt::LeftButton,Qt::NoModifier,up.center()); assert(treeSize->value()==19);
            QTest::mouseClick(treeSize,Qt::LeftButton,Qt::NoModifier,down.center()); assert(treeSize->value()==18);
            dialog->findChild<QSpinBox*>("editorFontSize")->setValue(24);
            dialog->findChild<QSpinBox*>("terminalFontSize")->setValue(16);
            dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
        });settingsAction->trigger();
        assert(QSettings().value("editor/historyMemoryMiB").toInt()==8 && QSettings().value("editor/historyDiskMiB").toInt()==16);
        for(auto* item:{editor,otherEditor}) {
            assert(item->font().family()==family && item->font().pointSize()==24);
            assert(item->verticalScrollBar()->pageStep()==std::max(1,item->viewport()->height()/(item->fontMetrics().height()+3)));
        }
        for(auto* item:{&window,&other}) {
            auto* tree=item->findChild<ProjectExplorer*>();assert(tree && tree->font().family()==family && tree->font().pointSize()==18);
        }
        for(auto* item:{&window,&other}) {
            auto* terminal=item->findChild<TerminalWidget*>();assert(terminal);
            assert(terminal->font().family()==family && terminal->font().pointSize()==16);
        }
        assert(editor->document()->buffer().text()==original && editor->lspRevision()==revision && !editor->isModified());
        assert(QSettings().value("fonts/terminal/family").toString()==family && QSettings().value("fonts/terminal/size").toInt()==16);
        // Font-only and unrelated saves must not rebuild the theme or corrupt the tree palette.
        int themeChanges=0;
        const auto themeConnection=QObject::connect(&ThemeManager::instance(),&ThemeManager::themeChanged,
            &window,[&]{++themeChanges;});
        for (int size : {26,22,24}) {
            QTimer::singleShot(0,[&,size]{
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()); assert(dialog);
                dialog->findChild<QSpinBox*>("editorFontSize")->setValue(size);
                dialog->findChild<QSpinBox*>("treeFontSize")->setValue(size-6);
                auto* pairs=dialog->findChild<QCheckBox*>("autoPairs"); assert(pairs);
                pairs->setChecked(!pairs->isChecked());
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            });
            settingsAction->trigger(); QApplication::processEvents();
            assert(themeChanges==0);
            for (auto* item : {&window,&other}) {
                auto* tree=item->findChild<ProjectExplorer*>();
                assert(tree->font().pointSize()==size-6);
                assert(tree->palette().color(QPalette::Text)==ThemeManager::instance().color("text.primary"));
            }
        }
        QObject::disconnect(themeConnection);
        // Reopening loads saved values; cancellation leaves both settings and widgets intact.
        QTimer::singleShot(0,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());assert(dialog);
            auto* size=dialog->findChild<QSpinBox*>("editorFontSize");assert(size && size->value()==24);
            assert(dialog->findChild<QFontComboBox*>("editorFontFamily")->currentFont().family()==family);
            assert(dialog->findChild<QSpinBox*>("terminalFontSize")->value()==16);
            size->setValue(40);dialog->findChild<QSpinBox*>("terminalFontSize")->setValue(30);dialog->reject();
        });settingsAction->trigger();
        assert(QSettings().value("fonts/editor/size").toInt()==24 && editor->font().pointSize()==24);
        assert(window.findChild<TerminalWidget*>()->font().pointSize()==16);
        MainWindow fresh;fresh.openPaths({text});
        fresh.findChild<QAction*>("view.terminal")->trigger();
        assert(fresh.findChild<TerminalWidget*>()->font().pointSize()==16);
        auto* freshEditor=fresh.findChild<EditorWidget*>();assert(freshEditor && freshEditor->font().pointSize()==24 && freshEditor->font().family()==family);
        assert(fresh.findChild<ProjectExplorer*>()->font().pointSize()==18);
        assert(waitFor([&]{return !freshEditor->isBusy();}));
        closeDiscard(fresh);closeDiscard(other);closeDiscard(window);
    }

    {
        ThemeManager::instance().initialize();
        MainWindow window; window.resize(1100,720); window.show(); window.openPaths({text});
        auto* editor=window.findChild<EditorWidget*>();
        assert(editor && waitFor([&]{return !editor->isBusy();}));
        auto* tree=window.findChild<ProjectExplorer*>(); assert(tree); tree->clear();
        QWidget* workspace=&window;
        QApplication::processEvents();
        const QImage baseline=workspace->grab().toImage();
        QImage image(workspace->size(),QImage::Format_RGB32);
        for(int y=0;y<image.height();++y) for(int x=0;x<image.width();++x)
            image.setPixelColor(x,y,QColor(80+x%150,40+y%170,90));
        const auto imageFile=directory.filePath("background.png"); assert(image.save(imageFile));
        QAction* settingsAction=nullptr;
        settingsAction=window.findChild<QAction*>("settings.interfaceLanguage");
        assert(settingsAction);
        const auto saveBackground=[&](const QString& path,int opacity) {
            QTimer::singleShot(0,[&,path,opacity]{
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()); assert(dialog);
                auto* field=dialog->findChild<QLineEdit*>("backgroundImage"); assert(field); field->setText(path);
                auto* spin=dialog->findChild<QSpinBox*>("backgroundOpacity"); assert(spin); spin->setValue(opacity);
                if(qEnvironmentVariableIsSet("TURTLE_CODE_BACKGROUND_PREVIEW")) dialog->grab().save(qEnvironmentVariable("TURTLE_CODE_BACKGROUND_PREVIEW")+".settings.png");
                dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();
            });
            settingsAction->trigger(); QApplication::processEvents();
        };
        saveBackground(imageFile,100);
        assert(QSettings().value("appearance/backgroundImage").toString()==imageFile);
        assert(WorkspaceBackground::instance().enabled());
        // Sample empty areas behind the tree, text, gutter and header. The
        // gradient must continue in workspace coordinates across all surfaces.
        const QVector<QPoint> samples{
            tree->viewport()->mapTo(workspace,QPoint(70,tree->viewport()->height()-45)),
            editor->viewport()->mapTo(workspace,QPoint(editor->viewport()->width()-60,editor->viewport()->height()-45)),
            editor->viewport()->mapTo(workspace,QPoint(2,editor->viewport()->height()-45)),
            window.findChild<QWidget*>("editorPaneHeader")->mapTo(workspace,QPoint(2,4)),
            QPoint(window.width()-40,window.menuBar()->height()/2),
            QPoint(200,window.height()-10)};
        const auto checkImage=[&](int opacity) {
            const auto selection = ThemeManager::instance().color("editor.selection");
            auto* findInput = editor->findChild<QLineEdit*>("fileFindInput");
            assert(findInput);
            findInput->ensurePolished();
            assert(QApplication::palette().color(QPalette::Highlight) == selection);
            assert(findInput->palette().color(QPalette::Highlight) == selection);
            assert(tree->palette().color(QPalette::Highlight) == selection);
            const auto actual=workspace->grab().toImage();
            for(const auto& point:samples) {
                const auto expected=image.pixelColor(point);
                const auto base=baseline.pixelColor(point);
                const auto got=actual.pixelColor(point);
                const auto channel=[&](int foreground,int background) {return (foreground*opacity+background*(100-opacity))/100;};
                if(std::abs(got.red()-channel(expected.red(),base.red()))>2) { fprintf(stderr,"background sample opacity=%d at %d,%d got=%d,%d,%d expected=%d,%d,%d base=%d,%d,%d\n",opacity,point.x(),point.y(),got.red(),got.green(),got.blue(),expected.red(),expected.green(),expected.blue(),base.red(),base.green(),base.blue()); }
                assert(std::abs(got.red()-channel(expected.red(),base.red()))<=2);
                assert(std::abs(got.green()-channel(expected.green(),base.green()))<=2);
                assert(std::abs(got.blue()-channel(expected.blue(),base.blue()))<=2);
            }
        };
        checkImage(100);
        if(qEnvironmentVariableIsSet("TURTLE_CODE_BACKGROUND_PREVIEW")) window.grab().save(qEnvironmentVariable("TURTLE_CODE_BACKGROUND_PREVIEW"));
        window.activateWindow();
        editor->setFocus();
        QApplication::processEvents();
        QTest::keyPress(editor,Qt::Key_Tab,Qt::ControlModifier);
        auto* switcher=window.findChild<QFrame*>("openFileSwitcher");
        auto* switchList=window.findChild<QListWidget*>("openFileSwitchList");
        assert(switcher->isVisible() && switchList->count()==1);
        const auto surface=window.grab().toImage();
        const QPoint padding=switcher->mapTo(&window,QPoint(switcher->width()/2,4));
        assert(surface.pixelColor(padding)==ThemeManager::instance().color("window.background"));
        if(qEnvironmentVariableIsSet("TURTLE_CODE_BACKGROUND_PREVIEW"))
            surface.save(qEnvironmentVariable("TURTLE_CODE_BACKGROUND_PREVIEW")+".wallpaper-switcher.png");
        QTest::keyClick(switchList,Qt::Key_Escape);
        QTest::keyRelease(editor,Qt::Key_Control);
        saveBackground(imageFile,35); checkImage(35);
        const auto wallpaperStyle = qApp->styleSheet();
        const auto startBackgroundLoad = [] {
            ThemeManager::instance().initialize(ThemeManager::BackgroundLoad::Asynchronous);
            assert(!WorkspaceBackground::instance().enabled());
        };
        startBackgroundLoad();
        assert(qApp->styleSheet() == wallpaperStyle);
        assert(waitFor([] { return WorkspaceBackground::instance().enabled(); }));
        checkImage(35);
        QTimer::singleShot(0,[&]{
            auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget()); assert(dialog);
            assert(dialog->findChild<QSpinBox*>("backgroundOpacity")->value()==35);
            dialog->findChild<QPushButton*>("removeBackgroundImage")->click(); dialog->reject();
        }); settingsAction->trigger(); checkImage(35);
        saveBackground(imageFile,0); checkImage(0);
        saveBackground(QString(),35); checkImage(0);
        assert(!WorkspaceBackground::instance().enabled());
        const auto plainStyle = qApp->styleSheet();
        // A successful load must not undo removal while its result is pending.
        QSettings().setValue("appearance/backgroundImage",imageFile);
        startBackgroundLoad();
        QSettings().remove("appearance/backgroundImage");
        ThemeManager::instance().refreshAppearance();
        assert(QThreadPool::globalInstance()->waitForDone(5000));
        QApplication::processEvents();
        assert(!WorkspaceBackground::instance().enabled());
        assert(qApp->styleSheet() == plainStyle);
        checkImage(0);
        // A disappeared image safely falls back to the theme on restart.
        QSettings().setValue("appearance/backgroundImage",directory.filePath("missing.png"));
        startBackgroundLoad();
        assert(qApp->styleSheet() == wallpaperStyle);
        assert(waitFor([&] { return qApp->styleSheet() == plainStyle; }));
        checkImage(0);
        QSettings().remove("appearance/backgroundImage");
        QSettings().remove("appearance/backgroundOpacity");
    }

    {
        QSettings().setValue("editor/autoPairs",true);
        MainWindow window;window.show();window.openPaths({text});
        auto* editor=window.findChild<EditorWidget*>();assert(editor && waitFor([&]{return !editor->isBusy();}));
        auto* line=window.findChild<QAction*>("editor.toggleLineComment");auto* block=window.findChild<QAction*>("editor.toggleBlockComment");
        assert(line && block && line->shortcut()==QKeySequence("Ctrl+/") && block->shortcut()==QKeySequence("Ctrl+Shift+A"));
        const auto original=editor->document()->buffer().text();
        window.activateWindow();editor->setFocus();QTest::qWait(30);
        QTest::keyClick(window.windowHandle(),Qt::Key_Tab);
        assert(editor->document()->buffer().text()=="    "+original && QApplication::focusWidget()==editor);
        QTest::keyClick(window.windowHandle(),Qt::Key_Tab,Qt::ShiftModifier);
        assert(editor->document()->buffer().text()==original && QApplication::focusWidget()==editor);
        line->trigger();
        assert(editor->document()->buffer().text()=="// "+original);QTest::keyClick(editor,Qt::Key_Z,Qt::ControlModifier);
        auto* settingsAction=window.findChild<QAction*>("settings.editor");
        assert(settingsAction);
        const auto setPairs=[&](bool enabled,bool save) {
            QTimer::singleShot(0,[&,enabled,save]{
                auto* dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());assert(dialog);
                auto* pairs=dialog->findChild<QCheckBox*>("autoPairs");assert(pairs);
                assert(dialog->findChild<QScrollArea*>());
                auto* buttons=dialog->findChild<QDialogButtonBox*>();assert(buttons && buttons->isVisible());
                assert(dialog->rect().contains(buttons->mapTo(dialog,buttons->rect().bottomRight())));
                assert(pairs->isChecked()==QSettings().value("editor/autoPairs",true).toBool());pairs->setChecked(enabled);
                if(save)dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();else dialog->reject();
            });settingsAction->trigger();
        };
        setPairs(false,true);assert(!QSettings().value("editor/autoPairs").toBool());
        QTest::keyClick(editor,Qt::Key_End,Qt::ControlModifier);QTest::keyClicks(editor,"(");assert(editor->document()->buffer().text()==original+"(");
        QTest::keyClick(editor,Qt::Key_Z,Qt::ControlModifier);
        setPairs(true,false);assert(!QSettings().value("editor/autoPairs").toBool());
        setPairs(true,true);QTest::keyClick(editor,Qt::Key_End,Qt::ControlModifier);QTest::keyClicks(editor,"(");
        assert(editor->document()->buffer().text()==original+"()");QTest::keyClick(editor,Qt::Key_Z,Qt::ControlModifier);
        closeDiscard(window);
    }

}
