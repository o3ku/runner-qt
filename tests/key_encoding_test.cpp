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
    TerminalWidget term;
    term.resize(800, 480);
    term.show();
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

    if (failures == 0) std::printf("key_encoding_test: all ok\n");
    return failures ? 1 : 0;
}
