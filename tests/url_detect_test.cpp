// Logic test for app/url_detect.h — plain-text URL detection.
#include <QCoreApplication>
#include <cstdio>

#include "url_detect.h"

using namespace urldetect;

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);

    auto m = findUrls("see https://example.com/path?q=1&r=2 end");
    CHECK(m.size() == 1);
    CHECK(m[0].url == "https://example.com/path?q=1&r=2");
    CHECK(m[0].start == 4);

    // Sentence punctuation and unbalanced brackets are trimmed.
    m = findUrls("(see https://example.com/a).");
    CHECK(m.size() == 1 && m[0].url == "https://example.com/a");
    // Balanced parens (Wikipedia style) are kept.
    m = findUrls("https://en.wikipedia.org/wiki/X_(disambiguation) ok");
    CHECK(m.size() == 1 &&
          m[0].url == "https://en.wikipedia.org/wiki/X_(disambiguation)");

    // www. gains a scheme; needs a dot in the host.
    m = findUrls("go to www.example.com/docs, please");
    CHECK(m.size() == 1 && m[0].url == "https://www.example.com/docs");
    CHECK(findUrls("www.localhost is not").isEmpty());
    CHECK(findUrls("awww.example.com").isEmpty());

    // Case-insensitive scheme, multiple URLs per row.
    m = findUrls("HTTP://A.COM and ftp://b.org/f.txt!");
    CHECK(m.size() == 2);
    CHECK(m[0].url == "HTTP://A.COM");
    CHECK(m[1].url == "ftp://b.org/f.txt");

    // Bare scheme with nothing after it is not a URL.
    CHECK(findUrls("https:// done").isEmpty());
    CHECK(findUrls("no links here").isEmpty());

    // urlAt hit / miss.
    const QString row = "x https://example.com y";
    CHECK(urlAt(row, 5).url == "https://example.com");
    CHECK(urlAt(row, 0).start < 0);
    CHECK(urlAt(row, row.size() - 1).start < 0);

    if (failures == 0) std::printf("url_detect_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
