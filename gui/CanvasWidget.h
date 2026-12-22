#ifndef LUA4RS_CANVAS_WIDGET_H
#define LUA4RS_CANVAS_WIDGET_H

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
    // "Copy image": the drawing at twice its size, on white (like the MCP image)
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    LuaDrawing _drawing;
};

#endif // LUA4RS_CANVAS_WIDGET_H
