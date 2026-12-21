// Settings form-control geometry (boss screenshot: combo/spin
// right-side icons looked larger than the input and widths
// differed). All form controls share one height, one right-button
// width; spin boxes must not grow taller than combos.
#include <QApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QLineEdit>
#include <QSpinBox>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QStyleOptionSpinBox>
#include <QtPlugin>
#if defined(RQ_HAVE_OFFSCREEN_PLUGIN) && defined(_WIN32)
Q_IMPORT_PLUGIN(QOffscreenIntegrationPlugin)
#endif
#include <cstdio>
#include "light_style.h"

static int failures = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %d: %s\n", __LINE__, #cond);              \
            ++failures;                                                 \
        }                                                               \
    } while (0)

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QFont font;
    font.setFamilies({"Microsoft YaHei", "Noto Sans CJK SC",
                      "DejaVu Sans"});
    font.setPointSize(10);
    app.setFont(font);
    app.setStyleSheet(kLightStyle);

    QWidget w;
    auto *form = new QFormLayout(&w);
    form->setContentsMargins(20, 16, 20, 16);
    auto *fam = new QFontComboBox(&w);
    fam->setFixedWidth(240);
    auto *size = new QSpinBox(&w);
    size->setFixedWidth(240);
    size->setValue(11);
    auto *lh = new QDoubleSpinBox(&w);
    lh->setFixedWidth(240);
    lh->setDecimals(2);
    lh->setValue(1.0);
    auto *cur = new QComboBox(&w);
    cur->setFixedWidth(240);
    cur->addItems({"a", "b"});
    auto *edit = new QLineEdit(&w);
    edit->setFixedWidth(240);
    form->addRow("font", fam);
    form->addRow("size", size);
    form->addRow("line", lh);
    form->addRow("cursor", cur);
    form->addRow("edit", edit);
    w.resize(460, 300);
    w.show();
    QApplication::processEvents();

    // One height for every control, spin included.
    CHECK(fam->height() == size->height());
    CHECK(size->height() == lh->height());
    CHECK(lh->height() == cur->height());
    CHECK(cur->height() == edit->height());

    // One right-button width: combo drop-down == spin up/down.
    QStyleOptionComboBox co;
    co.initFrom(cur);
    QRect arrow = cur->style()->subControlRect(
        QStyle::CC_ComboBox, &co, QStyle::SC_ComboBoxArrow, cur);
    QStyleOptionSpinBox so;
    so.initFrom(size);
    QRect up = size->style()->subControlRect(
        QStyle::CC_SpinBox, &so, QStyle::SC_SpinBoxUp, size);
    QRect down = size->style()->subControlRect(
        QStyle::CC_SpinBox, &so, QStyle::SC_SpinBoxDown, size);
    CHECK(arrow.width() == up.width());
    CHECK(up.width() == down.width());
    // Button strip stays inside the control (not taller than it),
    // and the two spin halves exactly tile the height.
    CHECK(arrow.height() == cur->height());
    CHECK(up.y() == 0 && down.y() + down.height() == size->height());
    CHECK(up.height() + down.height() == size->height());
    std::printf("height=%d buttonW=%d\n", cur->height(), arrow.width());
    std::printf(failures ? "%d failures\n" : "all ok\n", failures);
    return failures ? 1 : 0;
}
