// Toast XML: escaping, launch attribute, silent audio.
#include "win_toast.h"

#include <QCoreApplication>
#include <cstdio>

static int failures = 0;
#define CHECK(cond)                                                        \
    do {                                                                   \
        if (!(cond)) {                                                     \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);     \
            ++failures;                                                    \
        }                                                                  \
    } while (0)

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QString xml = win_toast::toastXml("任务完成：a<b>&\"c\"", "节点 · 点击打开会话",
                                      "host1\x1f" "sess1", true);
    // Launch payload is percent-encoded: a raw U+001F separator is
    // illegal in XML 1.0 and made LoadXml reject every toast.
    CHECK(xml.startsWith("<toast launch=\"host1%1Fsess1\">"));
    CHECK(!xml.contains(QChar(0x1f)));
    CHECK(xml.contains("<text>任务完成：a&lt;b&gt;&amp;&quot;c&quot;</text>"));
    CHECK(xml.contains("template=\"ToastGeneric\""));
    CHECK(!xml.contains("silent"));
    QString ctrl = win_toast::toastXml(
        QStringLiteral("a\x01\x1f" "b"), "x\ty", "", true);
    CHECK(ctrl.contains("<text>ab</text>"));
    CHECK(!ctrl.contains(QChar(0x01)));
    QString quiet = win_toast::toastXml("t", "b", "", false);
    CHECK(quiet.contains("<audio silent=\"true\"/>"));
    CHECK(QString::fromLatin1(win_toast::appUserModelId()) == "syrr.RunnerQt");
    // appLogoOverride: explicit amber logo beats the cached
    // shortcut icon; absent URI keeps the plain binding.
    QString logo = win_toast::toastXml(
        "t", "b", "", true, "file:///C:/x/toast-logo-amber-v1.png");
    CHECK(logo.contains("placement=\"appLogoOverride\""));
    CHECK(logo.contains("src=\"file:///C:/x/toast-logo-amber-v1.png\""));
    CHECK(!quiet.contains("appLogoOverride"));
#ifndef Q_OS_WIN
    CHECK(!win_toast::ensureIdentity());
    CHECK(!win_toast::show("t", "b", "", true, nullptr));
#endif
    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
