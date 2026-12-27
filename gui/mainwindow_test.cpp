/**************************************************************************
 *
 * Copyright 2026 Broadcom
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 *
 **************************************************************************/



/*
 * Smoke test for the main window: opens a trace, browses it, and replays it to
 * look up the state and to profile it.
 */


#include "mainwindow.h"
#include "graphing/graphview.h"

#include <functional>

#include <QAction>
#include <QApplication>
#include <QDialog>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QMessageBox>
#include <QMouseEvent>
#include <QSettings>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>
#include <QWheelEvent>

#include "gtest/gtest.h"


static QString traceFile;


class MainWindowTest : public ::testing::Test
{
protected:
    MainWindow window;
    QTimer dialogTimer;

    void SetUp() override
    {
        // Message boxes are modal, so would block the test forever
        QObject::connect(&dialogTimer, &QTimer::timeout, [] {
            if (auto box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                ADD_FAILURE() << "unexpected message: " << qPrintable(box->text());
                box->close();
            }
        });
        dialogTimer.start(100);

        window.show();
    }

    template <class T>
    T *child(const char *name)
    {
        T *object = window.findChild<T *>(QLatin1String(name));
        EXPECT_NE(object, nullptr) << name;
        return object;
    }

    static bool waitFor(const std::function<bool ()> &condition)
    {
        QElapsedTimer timer;
        timer.start();
        while (!condition()) {
            if (timer.hasExpired(60000) || HasFailure()) {
                return false;
            }
            QApplication::processEvents(QEventLoop::WaitForMoreEvents | QEventLoop::AllEvents, 100);
        }
        return true;
    }

    bool waitForCall(int callNo)
    {
        QString suffix = QStringLiteral(", Call %1").arg(callNo);
        return waitFor([&] {
            return child<QDockWidget>("detailsDock")->windowTitle().endsWith(suffix);
        });
    }

    QString details()
    {
        return child<QTextBrowser>("detailsWebView")->toPlainText();
    }
};


TEST_F(MainWindowTest, browse)
{
    window.loadTrace(traceFile);

    auto view = child<QTreeView>("callView");
    auto model = view->model();
    ASSERT_TRUE(waitFor([&] { return model->rowCount() == 7; }));

    // Frames are loaded on demand
    QString last;
    for (int i = 0; i < model->rowCount(); ++i) {
        QModelIndex frame = model->index(i, 0);
        view->setCurrentIndex(frame);
        view->expand(frame);
        ASSERT_TRUE(waitFor([&] { return model->rowCount(frame) > 0; })) << "frame " << i;
        for (int j = 0; j < model->rowCount(frame); ++j) {
            view->setCurrentIndex(model->index(j, 0, frame));
            last = details();
            EXPECT_FALSE(last.isEmpty()) << "frame " << i << ", row " << j;
        }
    }
    EXPECT_TRUE(last.contains(QLatin1String("glXDestroyContext"))) << qPrintable(last);
}


TEST_F(MainWindowTest, search)
{
    window.loadTrace(traceFile, 898);
    ASSERT_TRUE(waitForCall(898));
    EXPECT_TRUE(details().contains(QLatin1String("glVertex2f"))) << qPrintable(details());

    ASSERT_TRUE(QMetaObject::invokeMethod(&window, "slotSearchNext",
                                          Q_ARG(QString, QStringLiteral("glGenTextures")),
                                          Q_ARG(Qt::CaseSensitivity, Qt::CaseSensitive),
                                          Q_ARG(bool, false)));
    EXPECT_TRUE(waitForCall(905));
}


TEST_F(MainWindowTest, state)
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
    if (qEnvironmentVariableIsEmpty("DISPLAY")) {
        GTEST_SKIP() << "no display to replay on";
    }
#endif

    window.loadTrace(traceFile, 918);
    ASSERT_TRUE(waitForCall(918));

    child<QAction>("actionLookupState")->trigger();
    ASSERT_TRUE(waitFor([&] { return child<QDockWidget>("stateDock")->isVisible(); }));
    EXPECT_GT(child<QTreeWidget>("stateTreeWidget")->topLevelItemCount(), 0);
#ifndef Q_OS_DARWIN
    // The size of glretrace's window isn't available on macOS' CI
    EXPECT_GT(child<QTreeWidget>("surfacesTreeWidget")->topLevelItemCount(), 0);
#endif
}


TEST_F(MainWindowTest, profile)
{
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
    if (qEnvironmentVariableIsEmpty("DISPLAY")) {
        GTEST_SKIP() << "no display to replay on";
    }
#endif

    window.loadTrace(traceFile, 918);
    ASSERT_TRUE(waitForCall(918));

    // Accept the options, which are asked by a modal dialog
    QTimer::singleShot(0, [] {
        auto options = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        ASSERT_NE(options, nullptr);
        options->accept();
    });
    child<QAction>("actionProfile")->trigger();

    QWidget *dialog = nullptr;
    ASSERT_TRUE(waitFor([&] {
        dialog = QApplication::activeWindow();
        return dialog && dialog->objectName() == QLatin1String("ProfileDialog");
    }));

    // Draw, drag and zoom the graphs
    EXPECT_FALSE(dialog->grab().isNull());
    auto graphs = dialog->findChildren<GraphView *>();
    EXPECT_EQ(graphs.size(), 3);
    for (auto graph : graphs) {
        QPointF from(10, 10), to(20, 20);
        QMouseEvent press(QEvent::MouseButtonPress, from, graph->mapToGlobal(from),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(graph, &press);
        QMouseEvent move(QEvent::MouseMove, to, graph->mapToGlobal(to),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(graph, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, to, graph->mapToGlobal(to),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(graph, &release);
        for (int delta : {120, -120}) {
            QWheelEvent wheel(to, graph->mapToGlobal(to), QPoint(), QPoint(0, delta),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(graph, &wheel);
        }
    }
    EXPECT_FALSE(dialog->grab().isNull());
}


int
main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);

    if (argc != 2) {
        qCritical("usage: %s TRACE", argv[0]);
        return 1;
    }

    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }

    QApplication app(argc, argv);
    traceFile = QString::fromLocal8Bit(argv[1]);

    // Neither use nor change the user's settings
    QTemporaryDir settingsDir;
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDir.path());
    QCoreApplication::setOrganizationName("ApiTrace");
    QCoreApplication::setApplicationName("QApiTraceTest");

    return RUN_ALL_TESTS();
}
