#ifndef LUA4RS_CANVAS_WIDGET_H
#define LUA4RS_CANVAS_WIDGET_H

#include <QByteArray>
#include <QImage>
#include <QWidget>

#include "Lua/LuaCanvas.h"

class QPainter;

// Paints a drawing into target, scaled to fit with the aspect ratio kept and
// centred. Text is always drawn literally (never rich text). Usable for any
// paint device (widget, QImage).
void paintLuaDrawing(QPainter& painter, const LuaDrawing& drawing, const QRectF& target);

// Renders a drawing on white, scaled so that its longer side is maxSide
// pixels (at most twice its own size). Any thread.
QImage renderLuaDrawing(const LuaDrawing& drawing, int maxSide);

// A chat message (HTML, UTF-8) with the drawing as embedded PNG below the
// caption (plain text, may be empty), at most maxBytes long: drawn at its own
// size, smaller if it does not fit. Empty if even a small picture is too big.
// Any thread.
QByteArray luaDrawingToChatHtml(const LuaDrawing& drawing, const QString& caption, int maxBytes);

// Shows the drawing of one script (canvas.* functions); GUI thread only.
class CanvasWidget : public QWidget
{
    Q_OBJECT
public:
    explicit CanvasWidget(QWidget* parent = nullptr);
    // A drawing with an empty size shows a hint instead.
    void setDrawing(const LuaDrawing& drawing);

protected:
    void paintEvent(QPaintEvent* event) override;
    // "Copy image" on white (like the MCP image), at its own or twice its size
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    LuaDrawing _drawing;
};

#endif // LUA4RS_CANVAS_WIDGET_H
