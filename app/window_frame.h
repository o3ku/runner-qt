// Frameless window frame for Windows: system shadow, snap,
// resize edges and Snap Layouts with a custom-drawn titlebar.
//
// Adapted from LingCore/WinShun src/app/WindowFrame.{h,cpp}
// (https://github.com/LingCore/WinShun), simplified from its
// QML drag-area model to Qt Widgets: the titlebar widget is the
// caption, its buttons are controls, one button is the maximise
// button. Original code: Copyright (c) 2026 LingCore, MIT.
//
// MIT License
//
// Permission is hereby granted, free of charge, to any person
// obtaining a copy of this software and associated documentation
// files (the "Software"), to deal in the Software without
// restriction, including without limitation the rights to use,
// copy, modify, merge, publish, distribute, sublicense, and/or
// sell copies of the Software, and to permit persons to whom the
// Software is furnished to do so, subject to the following
// conditions:
//
// The above copyright notice and this permission notice shall be
// included in all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
// EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES
// OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
// HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
// WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
// FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
// OTHER DEALINGS IN THE SOFTWARE.
#pragma once

#include <QObject>
#include <QPointer>

class QWidget;

// Installs the native frame handling on a frameless top-level
// window. No-op off Windows (caller keeps its Qt fallback).
class WindowFrame : public QObject {
    Q_OBJECT
public:
    // titleBar: caption area; its child buttons stay clickable.
    // maximizeButton: hit-tested as HTMAXBUTTON (Snap Layouts);
    // hover/press state is reported via maximizeStateChanged so
    // the button can paint itself (Qt sees no mouse there).
    WindowFrame(QWidget *window, QWidget *titleBar,
                QWidget *maximizeButton, QObject *parent = nullptr);
    ~WindowFrame() override;

signals:
    void maximizeStateChanged(bool hovered, bool pressed);

private:
    struct Impl;
    friend struct Impl;
    Impl *impl_;
    Impl *impl() const { return impl_; }
};
