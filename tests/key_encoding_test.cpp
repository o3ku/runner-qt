// Key encoding regression test: Shift+Enter must not collapse to
// plain CR when the app pushed Kitty keyboard flags (pi does;
// consumed-shift used to make the encoder emit CR = submit).
// Ctrl+Enter sends LF (pi's Ctrl+J newline alias).
#include <QApplication>
#include <QtPlugin>
#ifdef RQ_HAVE_OFFSCREEN_PLUGIN
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <QKeyEvent>
#include <QClipboard>
#include <QLineEdit>
#include <QVBoxLayout>
#include <QWidget>
#include <cstdio>

#include "terminal.h"

static int failures = 0;
static void check(const QByteArray &got, const QByteArray &want,
                  const char *what) {
    if (got != want) {
        std::printf("FAIL %s: got %s want %s\n", what,
                    got.toHex(' ').constData(),
                    want.toHex(' ').constData());
        ++failures;
    }
}

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    // A focusable sibling (like the split pane / QTabWidget in
    // the real window) must not steal Tab for focus traversal:
    // in a shell, Tab is completion.
    QWidget window;
    auto *layout = new QVBoxLayout(&window);
    TerminalWidget term(&window);
    QLineEdit sibling(&window);
    layout->addWidget(&term);
    layout->addWidget(&sibling);
    window.resize(800, 480);
    window.show();
    window.activateWindow();
    term.setFocus();
    QApplication::processEvents();
    const bool termHadFocus =
        QApplication::focusWidget() == &term;
    QByteArray sent;
    QObject::connect(&term, &TerminalWidget::inputBytes,
                     [&sent](const QByteArray &data) { sent += data; });
    auto press = [&term, &sent](int key, Qt::KeyboardModifiers mods,
                                const QString &text) {
        sent.clear();
        QKeyEvent ev(QEvent::KeyPress, key, mods, text);
        QApplication::sendEvent(&term, &ev);
        return sent;
    };

    // Legacy mode (no Kitty push): modifyOtherKeys-style CSI.
    check(press(Qt::Key_Return, Qt::NoModifier, "\r"), "\r",
          "legacy enter");
    check(press(Qt::Key_Return, Qt::ShiftModifier, "\r"),
          "\x1b[27;2;13~", "legacy shift+enter");
    check(press(Qt::Key_Return, Qt::ControlModifier, ""), "\n",
          "legacy ctrl+enter is LF");
    // Tab is shell completion, not Qt focus traversal: plain
    // Tab must reach the program as HT, Shift+Tab as CSI Z.
    check(press(Qt::Key_Tab, Qt::NoModifier, "\t"), "\t",
          "legacy tab is HT (completion)");
    check(press(Qt::Key_Backtab, Qt::ShiftModifier, "\t"),
          "\x1b[Z", "legacy shift+tab is CSI Z");
    if (termHadFocus && QApplication::focusWidget() != &term) {
        std::printf("FAIL tab moved focus out of terminal\n");
        ++failures;
    }

    // pi pushes Kitty keyboard flags on start.
    term.feed("\x1b[>7u");
    check(press(Qt::Key_Return, Qt::NoModifier, "\r"), "\r",
          "kitty enter");
    check(press(Qt::Key_Return, Qt::ShiftModifier, "\r"),
          "\x1b[13;2u", "kitty shift+enter is CSI-u, not CR");
    check(press(Qt::Key_Return, Qt::ControlModifier, ""), "\n",
          "kitty ctrl+enter is LF");
    check(press(Qt::Key_Return, Qt::AltModifier, ""),
          "\x1b[13;3u", "kitty alt+enter");
    // Shifted printable still sends the character itself.
    check(press(Qt::Key_A, Qt::ShiftModifier, "A"), "A",
          "kitty shift+a");
    check(press(Qt::Key_Tab, Qt::NoModifier, "\t"), "\t",
          "kitty tab is HT (completion)");
    check(press(Qt::Key_Backtab, Qt::ShiftModifier, "\t"),
          "\x1b[9;2u", "kitty shift+tab is CSI-u");

    // Esc vs selection (boss rule): with a selection, plain
    // Esc cancels it locally and sends nothing (release too);
    // with no selection, Esc forwards to the program.
    term.feed("hello world\r\nsecond line\r\n");
    press(Qt::Key_A, Qt::ControlModifier | Qt::ShiftModifier, "");
    check(press(Qt::Key_Escape, Qt::NoModifier, "\x1b"), "",
          "esc with selection sends nothing");
    {
        sent.clear();
        QKeyEvent rel(QEvent::KeyRelease, Qt::Key_Escape,
                      Qt::NoModifier, "\x1b");
        QApplication::sendEvent(&term, &rel);
        check(sent, "", "esc release after selection-cancel swallowed");
    }
    // Kitty disambiguate may encode Esc as CSI 27u; either way
    // it must forward (non-empty), unlike the selection case.
    if (press(Qt::Key_Escape, Qt::NoModifier, "\x1b").isEmpty()) {
        std::printf("FAIL esc without selection forwards\n");
        ++failures;
    }

    // Locally handled copy/paste must consume the matching key-up
    // so Kitty report-events programs never receive an orphan release.
    press(Qt::Key_A, Qt::ControlModifier | Qt::ShiftModifier, "");
    sent.clear();
    QKeyEvent copyPress(QEvent::KeyPress, Qt::Key_C,
                        Qt::ControlModifier, "c");
    QApplication::sendEvent(&term, &copyPress);
    QKeyEvent copyRelease(QEvent::KeyRelease, Qt::Key_C,
                          Qt::ControlModifier, "c");
    QApplication::sendEvent(&term, &copyRelease);
    check(sent, "", "locally handled ctrl+c swallows kitty release");
    // A single safe line avoids the multi-line paste confirmation
    // dialog, which would block a headless run. Set it before the
    // first paste: the clipboard still holds the multi-line
    // selection copied above.
    QGuiApplication::clipboard()->setText("pasted");
    sent.clear();
    QKeyEvent pastePress(QEvent::KeyPress, Qt::Key_V,
                         Qt::ControlModifier, "v");
    QKeyEvent pasteRelease(QEvent::KeyRelease, Qt::Key_V,
                           Qt::ControlModifier, "v");
    QApplication::sendEvent(&term, &pastePress);
    check(sent, "pasted", "ctrl+v pastes the clipboard");
    sent.clear();
    QApplication::sendEvent(&term, &pasteRelease);
    check(sent, "", "locally handled ctrl+v swallows kitty release");
    if (failures == 0) std::printf("key_encoding_test: all ok\n");
    return failures ? 1 : 0;
}
