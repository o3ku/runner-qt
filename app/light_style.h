#pragma once
// RUNNER_LIGHT: bg #f2f3f5 panel #f8f8fa line #d9dbe1 fg
// #1c1d22 fg2 #5f616b accent #00a66a. Square corners.
// Brand amber (boss orange theme, v0.23.11): titlebar warm tint
// #f3e7d7, its bottom line #e3c9a8, main window 1px frame
// #d97706 (the logo amber), active tab amber underline.
// Interface accent/status colours stay as before.
// Extracted from main.cpp so tests can verify control geometry.
static const char *kLightStyle = R"(
QMainWindow, QWidget { background: #f2f3f5; color: #1c1d22; }
#mainFrame { background: #d97706; }
#titleBar { background: #f3e7d7; border-bottom: 1px solid #e3c9a8; }
#titleBar QLabel { color: #5f616b; }
#titleBar QLabel#appTitle { color: #1c1d22; font-weight: 600; }
#titleBar QToolButton { background: transparent; border: none; border-radius: 0;
                        padding: 4px 8px; color: #1c1d22; }
#titleBar QToolButton:hover { background: #efe0cb; }
#titleBar QToolButton:checked { background: #e9d5b8; }
#captionButton { background: transparent; border: none; border-radius: 0;
                 color: #1c1d22; padding: 0; font-family: "Segoe MDL2 Assets";
                 font-size: 10px; }
#captionButton:hover { background: #e5e5e5; }
#captionButton:pressed { background: #cccccc; }
#closeButton, #framelessCloseButton { background: transparent; border: none;
                 border-radius: 0; color: #1c1d22; padding: 0;
                 font-family: "Segoe MDL2 Assets"; font-size: 10px; }
#closeButton:hover, #framelessCloseButton:hover { background: #e81123; color: #ffffff; }
#closeButton:pressed { background: #f1707a; color: #ffffff; }
#framelessTitleBar { background: #f3e7d7; border-bottom: 1px solid #e3c9a8; }
#framelessTitleBar QLabel { color: #1c1d22; font-weight: 600; }
#framelessMaxButton { background: transparent; border: none; border-radius: 0; }
#framelessMaxButton:hover { background: #ecedf1; }
QSplitter::handle { background: #d9dbe1; }
QSplitter::handle:horizontal { width: 1px; }
QTabWidget::pane { border: none; border-top: 1px solid #d9dbe1; background: #f8f8fa; }
QTabBar::tab { background: #eceef2; color: #5f616b; border: none; border-radius: 0;
               padding: 6px 14px; }
QTabBar::tab:selected { background: #f8f8fa; color: #1c1d22; font-weight: 600;
               border-bottom: 2px solid #00a66a; }
#sessionTabs::pane { border: none; background: #faf4ed; }
/* TitleTabBar paints itself (incl. background); no QSS needed. */
#pickerPopup { background: #ffffff; border: 1px solid #cdd0d7; }
#pickerEdit { background: #ffffff; border: none;
              border-bottom: 1px solid #d9dbe1; border-radius: 0;
              padding: 9px 12px; color: #1c1d22; }
#pickerList { background: #ffffff; border: none; outline: none; }
#pickerFooter { background: #f8f8fa; border-top: 1px solid #d9dbe1;
                color: #8a8d99; font-size: 11px; padding: 4px 12px; }
#paneHeader { background: #eceef2; border-bottom: 1px solid #d9dbe1; }
#paneHeader QLabel { color: #5f616b; }
#paneCloseButton { background: transparent; border: none; border-radius: 0;
               color: #5f616b; padding: 0 6px; font-size: 13px; }
#paneCloseButton:hover { background: #e81123; color: #ffffff; }
#emptyCenter { background: #faf4ed; }
#emptyHint { color: #8a8d99; }
QPushButton { background: #ffffff; border: 1px solid #c6c9d1; border-radius: 0;
              padding: 5px 14px; color: #1c1d22; }
QPushButton:hover { background: #ecedf1; }
QPushButton:pressed { background: #d6d9e0; }
QMenu { background: #f8f8fa; border: 1px solid #cdd0d7; color: #1c1d22; }
QMenu::item { padding: 5px 24px 5px 12px; }
QMenu::item:selected { background: #d6d9e0; }
/* Form controls: one height, one right-button width, one arrow
   size across combo/spin/double-spin/line-edit. Without the
   height cap the spin boxes grow taller than combos (two stacked
   arrows drive sizeHint) and the button strip looks oversized. */
QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox { background: #ffffff; border: 1px solid #c6c9d1;
              border-radius: 0; padding: 3px 6px; color: #1c1d22;
              min-height: 20px; max-height: 20px; }
QSpinBox, QDoubleSpinBox, QComboBox { padding-right: 26px; }
/* Button strip lives INSIDE the 1px frame: subcontrol-origin
   padding (not border) + explicit heights. With origin:border
   and no height, the Windows native style sized the strip past
   the frame and painted over the right border (boss screenshot
   v0.16.10); Fusion + these explicit rects keep it inset. */
QSpinBox::up-button, QSpinBox::down-button,
QDoubleSpinBox::up-button, QDoubleSpinBox::down-button,
QComboBox::drop-down {
              subcontrol-origin: padding; width: 19px; border: none;
              border-left: 1px solid #e6e8ee; background: #f8f8fa; }
QSpinBox::up-button, QDoubleSpinBox::up-button {
              subcontrol-position: top right; height: 13px; }
QSpinBox::down-button, QDoubleSpinBox::down-button {
              subcontrol-position: bottom right; height: 13px; }
QComboBox::drop-down { subcontrol-position: top right; height: 26px; }
QSpinBox::up-button:hover, QSpinBox::down-button:hover,
QDoubleSpinBox::up-button:hover, QDoubleSpinBox::down-button:hover,
QComboBox::drop-down:hover { background: #ecedf1; }
QSpinBox::up-button:pressed, QSpinBox::down-button:pressed,
QDoubleSpinBox::up-button:pressed,
QDoubleSpinBox::down-button:pressed { background: #d6d9e0; }
QSpinBox::up-arrow, QDoubleSpinBox::up-arrow {
              image: url(:/icons/chevron-up.svg);
              width: 8px; height: 8px; }
QSpinBox::down-arrow, QDoubleSpinBox::down-arrow,
QComboBox::down-arrow {
              image: url(:/icons/chevron-down.svg);
              width: 8px; height: 8px; }
QComboBox QAbstractItemView { background: #ffffff; border: 1px solid #c6c9d1;
              selection-background-color: #d6d9e0; selection-color: #1c1d22; outline: none; }
QDialog { background: #f8f8fa; }
QLabel { background: transparent; }
#newPopup { background: #ffffff; border: 1px solid #cdd0d7; }
#toast { background: #1c1d22; color: #ffffff; padding: 6px 14px; }
#updateBanner { background: #e6f4ea; border-bottom: 1px solid #b7dfc2; }
#updateBanner QLabel { background: transparent; color: #14532d; }
#updateBanner QPushButton { background: #ffffff; border: 1px solid #9fd3ae;
                            border-radius: 0; padding: 3px 10px; color: #14532d; }
#updateBanner QPushButton:hover { background: #eef7f0; }
QProgressBar { background: #ffffff; border: 1px solid #d9dbe1; border-radius: 0;
               text-align: center; color: #1c1d22; }
QProgressBar::chunk { background: #00a66a; }
#paletteOverlay { background: #ffffff; border: 1px solid #cdd0d7; }
#paletteEdit { background: #ffffff; border: none; border-bottom: 1px solid #d9dbe1;
               border-radius: 0; padding: 9px 12px; color: #1c1d22; }
#paletteList { background: #ffffff; border: none; outline: none; }
#paletteFooter { background: #f8f8fa; border-top: 1px solid #d9dbe1;
                 color: #8a8d99; font-size: 11px; padding: 4px 12px; }
#settingsNav { background: #e2e4e9; }
#settingsNavButton { background: transparent; border: none; border-radius: 0;
                     text-align: left; padding: 0 12px; color: #1c1d22; }
#settingsNavButton:hover { background: #eceef2; }
#settingsNavButton:checked { background: #d6d9e0; }
QTableWidget { background: #ffffff; border: 1px solid #d9dbe1; gridline-color: #e6e8ee; }
QHeaderView::section { background: #f8f8fa; border: none; border-bottom: 1px solid #d9dbe1;
                       padding: 4px 8px; color: #5f616b; }
QScrollBar:vertical { background: transparent; width: 8px; margin: 0; }
QScrollBar:horizontal { background: transparent; height: 8px; margin: 0; }
QScrollBar::handle:horizontal { background: #c6c9d1; border-radius: 0; min-width: 24px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::handle:vertical { background: #c6c9d1; border-radius: 0; min-height: 24px; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
)";
