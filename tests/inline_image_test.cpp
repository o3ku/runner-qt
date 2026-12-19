// Logic test for app/inline_image.h — OSC 1337;File= scanning,
// argument parsing, and iTerm2 display-size semantics.
#include <QCoreApplication>
#include <cstdio>

#include "inline_image.h"

using namespace inlineimage;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

static QByteArray osc(const QByteArray &args, const QByteArray &b64,
                      bool bel = true) {
    return QByteArrayLiteral("\x1b]1337;File=") + args + ':' + b64 +
           (bel ? QByteArrayLiteral("\x07") : QByteArrayLiteral("\x1b\\"));
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);

    // Basic inline image between plain bytes, BEL terminated.
    {
        Scanner scanner;
        auto segs = scanner.feed("hi " + osc("inline=1;width=4", "QUJD") +
                                 " bye");
        CHECK(segs.size() == 3);
        CHECK(!segs[0].isImage && segs[0].bytes == "hi ");
        CHECK(segs[1].isImage);
        CHECK(segs[1].image.base64 == "QUJD");
        CHECK(segs[1].image.arg("width") == "4");
        CHECK(!segs[2].isImage && segs[2].bytes == " bye");
    }
    // ST terminated, split across chunks at awkward boundaries.
    {
        Scanner scanner;
        QByteArray whole = "x" + osc("inline=1", "QUJDRA==", false) + "y";
        QVector<Segment> all;
        for (int i = 0; i < whole.size(); i += 3)
            all += scanner.feed(whole.mid(i, 3));
        // Merge adjacent byte segments for the check.
        QByteArray bytes;
        int images = 0;
        for (const Segment &seg : all) {
            if (seg.isImage) {
                ++images;
                CHECK(seg.image.base64 == "QUJDRA==");
            } else {
                bytes += seg.bytes;
            }
        }
        CHECK(images == 1);
        CHECK(bytes == "xy");
        CHECK(!scanner.hasPending());
    }
    // No inline=1 (download) and other OSC 1337 commands pass through.
    {
        Scanner scanner;
        QByteArray dl = osc("name=Zm9v", "QUJD");
        auto segs = scanner.feed(dl);
        CHECK(segs.size() == 1 && !segs[0].isImage && segs[0].bytes == dl);
        QByteArray cwd = QByteArrayLiteral("\x1b]1337;CurrentDir=/tmp\x07");
        segs = scanner.feed(cwd);
        CHECK(segs.size() == 1 && !segs[0].isImage && segs[0].bytes == cwd);
    }
    // A partial prefix at a chunk end is held, then released when it
    // turns out not to be File=.
    {
        Scanner scanner;
        auto segs = scanner.feed("a\x1b]133");
        CHECK(segs.size() == 1 && segs[0].bytes == "a");
        CHECK(scanner.hasPending());
        segs = scanner.feed("7;CurrentDir=/x\x07");
        CHECK(segs.size() == 1 && !segs[0].isImage);
        CHECK(segs[0].bytes ==
              QByteArrayLiteral("\x1b]1337;CurrentDir=/x\x07"));
    }
    // Kitty APC and other escapes are untouched.
    {
        Scanner scanner;
        QByteArray kitty = QByteArrayLiteral("\x1b_Ga=T,f=32;QUJD\x1b\\");
        auto segs = scanner.feed(kitty);
        CHECK(segs.size() == 1 && !segs[0].isImage && segs[0].bytes == kitty);
    }

    // Sizing: cell 10x20, grid 80x24.
    auto sized = [](const QByteArray &args, QSize natural) {
        Parsed parsed;
        Scanner::parseContent(args + ":QUJD", &parsed);
        return displaySize(parsed, natural, 10, 20, 80, 24);
    };
    // Both auto: natural, capped to grid width (800px).
    CHECK(sized("inline=1", QSize(100, 50)) == QSize(100, 50));
    CHECK(sized("inline=1", QSize(1600, 800)) == QSize(800, 400));
    // Cells, aspect preserved by default.
    CHECK(sized("inline=1;width=4", QSize(100, 50)) == QSize(40, 20));
    CHECK(sized("inline=1;height=2", QSize(100, 50)) == QSize(80, 40));
    // Box + preserve: fit inside; without: exact box.
    CHECK(sized("inline=1;width=4;height=4", QSize(100, 50)) ==
          QSize(40, 20));
    CHECK(sized("inline=1;width=4;height=4;preserveAspectRatio=0",
                QSize(100, 50)) == QSize(40, 80));
    // px and % units.
    CHECK(sized("inline=1;width=30px", QSize(100, 50)) == QSize(30, 15));
    CHECK(sized("inline=1;width=50%", QSize(100, 50)) == QSize(400, 200));
    CHECK(sized("inline=1;height=50%", QSize(100, 50)) == QSize(480, 240));
    // Garbage falls back to auto.
    CHECK(sized("inline=1;width=wide", QSize(100, 50)) == QSize(100, 50));

    if (failures == 0)
        std::printf("inline_image_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
