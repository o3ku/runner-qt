// Pure-logic test: double-click word delimiter set -> codepoints.
#include <cstdio>
#include "word_delimiters.h"

static int failures = 0;
#define CHECK(cond) \
do { \
if (!(cond)) { \
std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
++failures; \
} \
} while (0)

int main() {
using namespace worddelimiters;
QString def = defaultDelimiters();
// Boss's set: space,(){}[]'"，。"";：；｛｝（）
for (QChar c: QStringLiteral(",(){}[]'\";"))
CHECK(def.contains(c));
for (const char *c: {"，", "。", "“", "”", "：", "；", "",
"｛", "｝", "（", "）"})
CHECK(def.contains(QString::fromUtf8(c)));

QVector<uint32_t> cps = codepoints(def);
CHECK(cps.size() == def.toUcs4().size()); // no duplicates in default
CHECK(cps.contains(0x20)); // space
CHECK(cps.contains(0xFF0C)); // ，
CHECK(cps.contains(0x3002)); // 。
CHECK(cps.contains(0x201C)); // “
CHECK(cps.contains(0x201D)); //”
CHECK(cps.contains(0xFF1A)); // ：
CHECK(cps.contains(0xFF1B)); // ；
CHECK(cps.contains(0x3010)); // 【
CHECK(cps.contains(0xFF5B)); // ｛
CHECK(cps.contains(0xFF08)); // （

// De-duplication, order preserved.
CHECK(codepoints(QStringLiteral("aabca")) ==
QVector<uint32_t>({0x61, 0x62, 0x63}));
// Surrogate pair collapses to one scalar.
CHECK(codepoints(QString::fromUcs4(U"\U0001F600x")) ==
QVector<uint32_t>({0x1F600, 0x78}));
// Empty = library defaults (option left unset).
CHECK(codepoints(QString()).isEmpty());

if (!failures)
std::printf("word_delimiters_test: all checks passed\n");
return failures? 1: 0;
}
