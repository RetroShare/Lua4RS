#include "CanvasWidget.h"

#include <QClipboard>
#include <QContextMenuEvent>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QMenu>
#include <QPainter>
#include <QPen>

namespace {
// Where a drawing of the given size lands in target: scaled to fit, centred.
QRectF fitted(const QSizeF& size, const QRectF& target)
{
    if(size.isEmpty() || target.isEmpty()) return QRectF();
    const QSizeF scaled = size.scaled(target.size(), Qt::KeepAspectRatio);
    return QRectF(target.x() + (target.width() - scaled.width()) / 2,
                  target.y() + (target.height() - scaled.height()) / 2,
                  scaled.width(), scaled.height());
}
}

void paintLuaDrawing(QPainter& painter, const LuaDrawing& drawing, const QRectF& target)
{
    const QRectF area = fitted(drawing.size, target);
    if(area.isEmpty()) return;
    painter.save();
    painter.translate(area.topLeft());
    painter.scale(area.width() / drawing.size.width(), area.height() / drawing.size.height());
    painter.setClipRect(QRectF(QPointF(0, 0), drawing.size));
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::TextAntialiasing);
    for(const LuaCanvasCommand& command : drawing.commands)
    {
        const QColor color = QColor::fromRgb(command.color);
        switch(command.type)
        {
        case LuaCanvasCommand::Line:
        {
            QPen pen(color, command.width); // width 0: thinnest line the screen can show
            pen.setCapStyle(Qt::FlatCap);
            painter.setPen(pen);
            painter.drawLine(command.points.value(0), command.points.value(1));
            break;
        }
        case LuaCanvasCommand::Rect:
            painter.fillRect(command.rect, color);
            break;
        case LuaCanvasCommand::Pie:
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawPie(command.rect, qRound(command.start * 16), qRound(command.span * 16));
            break;
        case LuaCanvasCommand::Polygon:
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawPolygon(command.points, Qt::WindingFill);
            break;
        case LuaCanvasCommand::Text:
        {
            QFont font;
            font.setPixelSize(qMax(1, qRound(command.size))); // drawing units, scaled with the drawing
            font.setHintingPreference(QFont::PreferNoHinting); // keeps right-aligned labels in place when scaled
            const QFontMetricsF metrics(font);
            const qreal width = metrics.horizontalAdvance(command.text);
            const qreal dx = command.align == Qt::AlignHCenter ? -width / 2
                           : command.align == Qt::AlignRight ? -width : 0;
            painter.save();
            painter.translate(command.at);
            if(command.angle != 0) painter.rotate(command.angle);
            painter.setFont(font);
            painter.setPen(color);
            // Plain text: QPainter::drawText never interprets markup.
            painter.drawText(QPointF(dx, (metrics.ascent() - metrics.descent()) / 2), command.text);
            painter.restore();
            break;
        }
        }
    }
    painter.restore();
}

QImage renderLuaDrawing(const LuaDrawing& drawing, int maxSide)
{
    const qreal longer = qMax(drawing.size.width(), drawing.size.height());
    if(longer <= 0 || maxSide <= 0) return QImage();
    const qreal scale = qMin<qreal>(2.0, maxSide / longer);
    const QSize size = (drawing.size * scale).toSize().expandedTo(QSize(1, 1));
    QImage image(size, QImage::Format_ARGB32_Premultiplied); // RGB32 may get coloured subpixel text
    image.fill(Qt::white);
    QPainter painter(&image);
    paintLuaDrawing(painter, drawing, QRectF(image.rect()));
    painter.end();
    return image;
}

CanvasWidget::CanvasWidget(QWidget* parent) : QWidget(parent)
{
    setMinimumSize(120, 90);
}

void CanvasWidget::setDrawing(const LuaDrawing& drawing)
{
    _drawing = drawing;
    update();
}

void CanvasWidget::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    const QRectF target = QRectF(rect()).adjusted(6, 6, -6, -6);
    if(_drawing.size.isEmpty())
    {
        painter.setPen(palette().color(QPalette::Disabled, QPalette::WindowText));
        painter.drawText(target, Qt::AlignCenter | Qt::TextWordWrap,
                         tr("This script has not drawn anything yet.\n\n"
                            "Scripts draw here with the canvas functions, for example\n"
                            "canvas.rect(10, 10, 120, 60, \"#3366cc\").\n"
                            "Then click Run. See Example → Examples → canvasDemo."));
        return;
    }
    // Outline of the drawing area, so its size is visible on any background.
    painter.setPen(palette().color(QPalette::Mid));
    painter.drawRect(fitted(_drawing.size, target).adjusted(-0.5, -0.5, 0.5, 0.5));
    paintLuaDrawing(painter, _drawing, target);
}

void CanvasWidget::contextMenuEvent(QContextMenuEvent* event)
{
    if(_drawing.size.isEmpty()) return;
    // Its own size, e.g. for a chat; twice that is sharp on high-DPI screens and
    // in documents (the longer side at most 4096 pixels).
    const QSize size = _drawing.size.toSize();
    const int longer = qMax(size.width(), size.height());
    const int larger = qMin(2 * longer, 4096);
    const QSize largerSize = (QSizeF(size) * (qreal(larger) / longer)).toSize();
    QMenu menu(this);
    menu.addAction(tr("Copy image (%1 × %2)").arg(size.width()).arg(size.height()));
    QAction* twice = larger > longer ? menu.addAction(tr("Copy image, larger (%1 × %2)")
                                                     .arg(largerSize.width()).arg(largerSize.height()))
                                     : nullptr;
    const QAction* chosen = menu.exec(event->globalPos());
    if(!chosen) return;
    QGuiApplication::clipboard()->setImage(renderLuaDrawing(_drawing, chosen == twice ? larger : longer));
}
