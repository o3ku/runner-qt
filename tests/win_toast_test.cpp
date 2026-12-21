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
    CHECK(xml.startsWith("<toast launch=\"host1\x1f" "sess1\">"));
    CHECK(xml.contains("<text>任务完成：a&lt;b&gt;&amp;&quot;c&quot;</text>"));
    CHECK(xml.contains("template=\"ToastGeneric\""));
    CHECK(!xml.contains("silent"));
    QString quiet = win_toast::toastXml("t", "b", "", false);
    CHECK(quiet.contains("<audio silent=\"true\"/>"));
    CHECK(QString::fromLatin1(win_toast::appUserModelId()) == "syrr.RunnerQt");
#ifndef Q_OS_WIN
    CHECK(!win_toast::ensureIdentity());
    CHECK(!win_toast::show("t", "b", "", true, nullptr));
#endif
    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
