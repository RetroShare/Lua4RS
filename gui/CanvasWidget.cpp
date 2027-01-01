#include "CanvasWidget.h"

#include <algorithm>
#include <utility>
#include <vector>

#include <QBuffer>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QHash>
#include <QMenu>
#include <QPainter>
#include <QPen>
#include <QSet>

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

namespace {
// PNG with a palette of the picture's own: a few times smaller than true colour.
// The colours of the drawing stay exact, the rest are the most frequent blends
// of smooth edges. (Qt's default palette is a fixed one and shifts the colours.)
QByteArray palettePng(const LuaDrawing& drawing, const QImage& picture)
{
    const int maxColors = 256;
    const QImage image = picture.convertToFormat(QImage::Format_RGB32);
    QVector<QRgb> palette;
    QSet<QRgb> known;
    const auto add = [&](QRgb color, int limit) {
        if(palette.size() >= limit || known.contains(color)) return;
        known.insert(color);
        palette.append(color);
    };
    add(qRgb(255, 255, 255), maxColors);
    for(const LuaCanvasCommand& command : drawing.commands) add(command.color, maxColors / 2);

    QHash<QRgb, int> counts;
    for(int y = 0; y < image.height(); ++y)
    {
        const QRgb* line = reinterpret_cast<const QRgb*>(image.constScanLine(y));
        for(int x = 0; x < image.width(); ++x) ++counts[line[x]];
    }
    std::vector<std::pair<int, QRgb>> byCount;
    byCount.reserve(size_t(counts.size()));
    for(auto it = counts.constBegin(); it != counts.constEnd(); ++it) byCount.emplace_back(-it.value(), it.key());
    std::sort(byCount.begin(), byCount.end());
    for(const auto& entry : byCount) add(entry.second, maxColors);

    QByteArray png;
    QBuffer buffer(&png);
    if(!buffer.open(QIODevice::WriteOnly) ||
       !image.convertToFormat(QImage::Format_Indexed8, palette, Qt::ThresholdDither)
             .save(&buffer, "PNG", 0)) // 0: smallest file
        return QByteArray();
    return png;
}

// Plain text as XML content: RetroShare reads chat messages as XML first.
QString escapedCaption(const QString& caption)
{
    QString plain;
    plain.reserve(caption.size());
    for(const QChar c : caption)
        if(c == QLatin1Char('\n') || (c.category() != QChar::Other_Control && c.unicode() < 0xfffe)) plain += c;
    return plain.toHtmlEscaped().replace(QLatin1Char('\n'), QLatin1String("<br/>"));
}
}

QByteArray luaDrawingToChatHtml(const LuaDrawing& drawing, const QString& caption, int maxBytes)
{
    const int largest = 1280, smallest = 200; // longer side in pixels
    // One root element: RetroShare drops text in front of the first tag.
    QByteArray head = "<body>";
    if(!caption.isEmpty()) head += escapedCaption(caption).toUtf8() + "<br/>";
    head += "<img src=\"data:image/png;base64,";
    const QByteArray tail = "\"/></body>";

    int side = qMin(largest, qRound(qMax(drawing.size.width(), drawing.size.height())));
    while(true)
    {
        const QImage image = renderLuaDrawing(drawing, side);
        if(image.isNull()) return QByteArray();
        const QByteArray png = palettePng(drawing, image);
        if(png.isEmpty()) return QByteArray();
        const QByteArray html = head + png.toBase64() + tail;
        if(html.size() <= maxBytes) return html;
        if(side <= smallest) return QByteArray();
        side = qMax(smallest, side * 85 / 100);
    }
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
