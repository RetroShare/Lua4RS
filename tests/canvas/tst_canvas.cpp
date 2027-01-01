// Tests for canvas.* (LuaCanvas) and its painter, no RetroShare needed.
// Build: qmake canvas.pro && make && ./tst_canvas
// Render a script to an image (sandbox-readonly, as in Lua4RS):
//   ./tst_canvas --render ../../scripts/charts/canvasDemo.lua demo.png
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include <QFile>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QXmlStreamReader>

#include <lua.hpp>

#include "LuaCanvas.h"
#include "LuaExecutionGuard.h"
#include "LuaSandbox.h"
#include "CanvasWidget.h"

namespace {
int failures = 0;
int checks = 0;

void check(bool condition, const char* what, int line)
{
    ++checks;
    if(!condition) { ++failures; std::printf("FAIL  line %d: %s\n", line, what); }
}
#define CHECK(cond) check((cond), #cond, __LINE__)

LuaSandbox::MemoryLimiter memory;
std::atomic<bool> cancel{false};

// The same setup as LuaCore: guarded bindings in a registered namespace.
lua_State* newState(LuaCanvas& canvas)
{
    lua_State* L = LuaSandbox::newState(&memory);
    luaL_openlibs(L);
    LuaSandbox::snapshot(L);
    LuaCanvas::install(L, &canvas);
    const struct { const char* name; lua_CFunction f; } functions[] = {
        { "size", LuaCanvas::luaSize }, { "clear", LuaCanvas::luaClear }, { "line", LuaCanvas::luaLine },
        { "rect", LuaCanvas::luaRect }, { "pie", LuaCanvas::luaPie }, { "polygon", LuaCanvas::luaPolygon },
        { "text", LuaCanvas::luaText },
    };
    lua_newtable(L);
    for(const auto& function : functions)
    {
        const std::string fullName = std::string("canvas.") + function.name;
        LuaSandbox::pushGuardedFunction(L, function.f, LuaAccess::Read, fullName.c_str());
        lua_setfield(L, -2, function.name);
    }
    LuaSandbox::registerNamespace(L, "canvas");
    lua_setglobal(L, "canvas");
    return L;
}

// One run as sandbox-readonly, like a script approved for nothing. Returns ""
// on success, else the Lua error.
QString run(lua_State* L, LuaCanvas& canvas, const QByteArray& code)
{
    canvas.begin();
    QString error;
    LuaExecutionGuard guard(L, cancel, std::chrono::seconds(5), LuaTrust::SandboxReadOnly);
    LuaSandbox::MemoryScope scope(memory, true);
    if(LuaSandbox::load(L, code.constData(), size_t(code.size()), "test.lua", LuaTrust::SandboxReadOnly) != LUA_OK ||
       lua_pcall(L, 0, 0, 0) != LUA_OK)
    {
        error = QString::fromUtf8(lua_tostring(L, -1));
        lua_pop(L, 1);
    }
    return error;
}

// The picture of a chat message and its text (<br/> as line break); error is
// set if the message is not well-formed XML.
QImage chatImage(const QByteArray& html, QString& text, QString& error)
{
    QImage image;
    text.clear();
    QXmlStreamReader xml(html);
    while(!xml.atEnd())
    {
        xml.readNext();
        if(xml.isCharacters()) text += xml.text().toString();
        else if(xml.isStartElement() && xml.name() == QLatin1String("br")) text += QLatin1Char('\n');
        else if(xml.isStartElement() && xml.name() == QLatin1String("img"))
        {
            const QString src = xml.attributes().value(QLatin1String("src")).toString();
            const QString prefix = QStringLiteral("data:image/png;base64,");
            if(src.startsWith(prefix)) image.loadFromData(QByteArray::fromBase64(src.mid(prefix.size()).toLatin1()), "PNG");
        }
    }
    error = xml.hasError() ? xml.errorString() : QString();
    return image;
}

int render(const char* script, const char* image)
{
    QFile file(QString::fromLocal8Bit(script));
    if(!file.open(QIODevice::ReadOnly)) { std::printf("cannot read %s\n", script); return 1; }
    LuaCanvas canvas;
    lua_State* L = newState(canvas);
    const QString error = run(L, canvas, file.readAll());
    if(!error.isEmpty()) { std::printf("Lua error: %s\n", error.toUtf8().constData()); return 1; }
    const LuaDrawing drawing = canvas.take();
    QImage picture(QSize(qRound(drawing.size.width() * 2), qRound(drawing.size.height() * 2)) + QSize(40, 40),
                   QImage::Format_ARGB32_Premultiplied);
    picture.fill(QColor("#c0c0c0")); // shows the letterbox around the drawing
    {
        QPainter painter(&picture);
        paintLuaDrawing(painter, drawing, QRectF(picture.rect()).adjusted(20, 20, -20, -20));
    }
    lua_close(L);
    std::printf("%d commands, %gx%g\n", int(drawing.commands.size()), drawing.size.width(), drawing.size.height());
    return picture.save(QString::fromLocal8Bit(image)) ? 0 : 1;
}
} // namespace

int main(int argc, char** argv)
{
#ifndef Q_OS_WIN // Windows: the native plugin needs no display; offscreen would find no fonts there
    if(qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
#endif
    QGuiApplication app(argc, argv); // fonts for text
    if(argc == 4 && std::strcmp(argv[1], "--render") == 0) return render(argv[2], argv[3]);

    LuaCanvas canvas;
    lua_State* L = newState(canvas);
    QString error;

    // a run without canvas calls publishes nothing
    CHECK(run(L, canvas, "local x = 1").isEmpty());
    CHECK(!canvas.used());

    // every function, default size, values as given
    CHECK(run(L, canvas,
              "canvas.line(1, 2, 3, 4, '#ff0000')\n"
              "canvas.line(1, 2, 3, 4, '#00FF00', 0)\n"
              "canvas.rect(50, 60, -40, -20, '#0000ff')\n"
              "canvas.pie(100, 100, 50, 90, -120, '#123456')\n"
              "canvas.polygon({0, 0, 10, 0, 5, 8}, '#abcdef')\n"
              "canvas.text(5, 6, '<b>&amp;</b>', '#000000', nil, 'right', -90)\n").isEmpty());
    CHECK(canvas.used());
    {
        const LuaDrawing d = canvas.take();
        CHECK(d.size == QSizeF(400, 300));
        CHECK(d.commands.size() == 6);
        CHECK(d.commands[0].type == LuaCanvasCommand::Line && d.commands[0].width == 1);
        CHECK(d.commands[0].color == qRgb(255, 0, 0));
        CHECK(d.commands[1].width == 0 && d.commands[1].color == qRgb(0, 255, 0));
        CHECK(d.commands[2].rect == QRectF(10, 40, 40, 20)); // normalized
        CHECK(d.commands[3].rect == QRectF(50, 50, 100, 100) && d.commands[3].start == 90 && d.commands[3].span == -120);
        CHECK(d.commands[4].points.size() == 3 && d.commands[4].points[2] == QPointF(5, 8));
        CHECK(d.commands[5].text == "<b>&amp;</b>"); // kept literally
        CHECK(d.commands[5].size == 12 && d.commands[5].align == Qt::AlignRight && d.commands[5].angle == -90);
        CHECK(!canvas.used()); // take() starts over
    }

    // size and clear start over; clear with a color fills the whole drawing
    CHECK(run(L, canvas, "canvas.rect(0, 0, 1, 1, '#000000') canvas.size(800, 200) canvas.clear('#ffffff')").isEmpty());
    {
        const LuaDrawing d = canvas.take();
        CHECK(d.size == QSizeF(800, 200));
        CHECK(d.commands.size() == 1 && d.commands[0].rect == QRectF(0, 0, 800, 200));
    }
    CHECK(run(L, canvas, "canvas.rect(0, 0, 1, 1, '#000000') canvas.clear()").isEmpty());
    CHECK(canvas.used() && canvas.take().commands.isEmpty()); // an empty drawing replaces the old one

    // invalid arguments are Lua errors naming the function
    error = run(L, canvas, "canvas.line(0, 0, 1, 1, 'red')");
    CHECK(error.contains("line") && error.contains("#rrggbb"));
    CHECK(run(L, canvas, "canvas.rect(0, 0, 1, 1, '#12345')").contains("#rrggbb"));
    CHECK(run(L, canvas, "canvas.rect(0, 0, 1, 1, '#gggggg')").contains("#rrggbb"));
    CHECK(run(L, canvas, "canvas.rect(0, 0, 1, 1)").contains("bad argument #5"));
    CHECK(run(L, canvas, "canvas.rect(0/0, 0, 1, 1, '#000000')").contains("between"));     // NaN
    CHECK(run(L, canvas, "canvas.rect(math.huge, 0, 1, 1, '#000000')").contains("between"));
    CHECK(run(L, canvas, "canvas.rect(10001, 0, 1, 1, '#000000')").contains("between"));
    CHECK(run(L, canvas, "canvas.size(5, 100)").contains("between"));
    CHECK(run(L, canvas, "canvas.size(100, 5000)").contains("between"));
    CHECK(run(L, canvas, "canvas.line(0, 0, 1, 1, '#000000', 101)").contains("between"));
    CHECK(run(L, canvas, "canvas.pie(0, 0, -1, 0, 90, '#000000')").contains("between"));
    CHECK(run(L, canvas, "canvas.pie(0, 0, 1, 0, 361, '#000000')").contains("between"));
    CHECK(run(L, canvas, "canvas.text(0, 0, 'x', '#000000', 12, 'middle')").contains("middle"));
    CHECK(run(L, canvas, "canvas.text(0, 0, 'x', '#000000', 0)").contains("between"));
    CHECK(run(L, canvas, "canvas.text(0, 0, 'x', '#000000', 12, 'left', 400)").contains("between"));
    CHECK(run(L, canvas, "canvas.text(0, 0, nil, '#000000')").contains("bad argument #3"));

    // text: 200 characters, counted as characters, not bytes
    CHECK(run(L, canvas, "canvas.text(0, 0, string.rep('\xc3\xa4', 200), '#000000')").isEmpty());
    CHECK(canvas.take().commands.value(0).text.size() == 200);
    CHECK(run(L, canvas, "canvas.text(0, 0, string.rep('a', 201), '#000000')").contains("200 characters"));
    CHECK(run(L, canvas, "canvas.text(0, 0, string.rep('\\x80', 801), '#000000')").contains("200 characters"));

    // polygons: 3..100 points, numbers only, raw table access
    CHECK(run(L, canvas, "canvas.polygon({0, 0, 1, 1}, '#000000')").contains("3 to 100 points"));
    CHECK(run(L, canvas, "canvas.polygon({0, 0, 1, 1, 2}, '#000000')").contains("3 to 100 points"));
    CHECK(run(L, canvas, "local t = {} for i = 1, 202 do t[i] = 0 end canvas.polygon(t, '#000000')").contains("3 to 100 points"));
    CHECK(run(L, canvas, "local t = {} for i = 1, 200 do t[i] = i end canvas.polygon(t, '#000000')").isEmpty());
    CHECK(canvas.take().commands.value(0).points.size() == 100);
    CHECK(run(L, canvas, "canvas.polygon({0, 0, 1, 'x', 2, 2}, '#000000')").contains("element 4"));
    CHECK(run(L, canvas, "canvas.polygon(setmetatable({}, {__len = function() return 6 end, "
                         "__index = function() return 1 end}), '#000000')").contains("3 to 100 points"));
    CHECK(run(L, canvas, "canvas.polygon('0,0,1,1,2,2', '#000000')").contains("table expected"));

    // at most 5000 commands per drawing; a polygon costs its points; size/clear start over
    CHECK(run(L, canvas, "for i = 1, 5000 do canvas.rect(0, 0, 1, 1, '#000000') end").isEmpty());
    CHECK(canvas.take().commands.size() == 5000);
    CHECK(run(L, canvas, "for i = 1, 5001 do canvas.rect(0, 0, 1, 1, '#000000') end").contains("at most 5000"));
    CHECK(run(L, canvas, "for i = 1, 4998 do canvas.rect(0, 0, 1, 1, '#000000') end "
                         "canvas.polygon({0, 0, 1, 0, 1, 1}, '#000000')").contains("at most 5000"));
    CHECK(canvas.take().commands.size() == 4998); // the failing call added nothing
    CHECK(run(L, canvas, "for i = 1, 5000 do canvas.rect(0, 0, 1, 1, '#000000') end canvas.clear() "
                         "canvas.rect(0, 0, 1, 1, '#000000')").isEmpty());
    CHECK(canvas.take().commands.size() == 1);

    // painting: colours land where the commands say, scaled with the aspect ratio kept
    CHECK(run(L, canvas, "canvas.size(100, 50) canvas.clear('#ffffff') canvas.rect(0, 0, 50, 50, '#ff0000') "
                         "canvas.text(75, 25, 'Hi', '#000000', 20, 'center')").isEmpty());
    {
        const LuaDrawing d = canvas.take();
        QImage image(200, 200, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        {
            QPainter painter(&image);
            paintLuaDrawing(painter, d, QRectF(image.rect()));
        }
        CHECK(image.pixel(10, 60) == qRgb(255, 0, 0));      // drawing is 200x100, centred: y 50..150
        CHECK(qAlpha(image.pixel(10, 20)) == 0);            // letterbox stays untouched
        CHECK(image.pixel(190, 60) == qRgb(255, 255, 255)); // background
        bool text = false;                                  // something dark around the text anchor
        for(int x = 120; x < 180 && !text; ++x)
            for(int y = 80; y < 120 && !text; ++y) text = qGray(image.pixel(x, y)) < 100;
        CHECK(text);
    }

    // renderLuaDrawing (MCP image): on white, longer side maxSide but at most
    // twice the drawing; runs on the JSON API thread, so render off the GUI thread
    CHECK(run(L, canvas, "canvas.size(100, 50) canvas.rect(0, 0, 50, 50, '#ff0000') "
                         "canvas.text(75, 25, 'Hi', '#000000', 20, 'center')").isEmpty());
    {
        const LuaDrawing d = canvas.take();
        QImage image;
        std::thread([&]() { image = renderLuaDrawing(d, 1280); }).join();
        CHECK(image.size() == QSize(200, 100));
        CHECK(image.pixel(10, 10) == qRgb(255, 0, 0));
        CHECK(image.pixel(190, 10) == qRgb(255, 255, 255)); // unpainted: white
        bool text = false;
        for(int x = 120; x < 180 && !text; ++x)
            for(int y = 30; y < 70 && !text; ++y) text = qGray(image.pixel(x, y)) < 100;
        CHECK(text);
        CHECK(renderLuaDrawing(d, 50).size() == QSize(50, 25));
        CHECK(renderLuaDrawing(LuaDrawing(), 1280).isNull());
    }
    CHECK(run(L, canvas, "canvas.size(4096, 10)").isEmpty());
    CHECK(renderLuaDrawing(canvas.take(), 1280).size() == QSize(1280, 3));

    // luaDrawingToChatHtml (chat.sendCanvas): well-formed, within the limit,
    // colours of the drawing exact, caption literal; off the GUI thread
    CHECK(run(L, canvas, "canvas.size(600, 300) canvas.rect(0, 0, 300, 300, '#4e79a7') "
                         "canvas.text(450, 150, 'Hi', '#000000', 20, 'center')").isEmpty());
    {
        const LuaDrawing d = canvas.take();
        const QString caption = QString::fromUtf8("a <b> & \"\xc3\xa4\"\x01\nsecond :)");
        QByteArray html;
        std::thread([&]() { html = luaDrawingToChatHtml(d, caption, 31000); }).join();
        CHECK(!html.isEmpty() && html.size() <= 31000);
        QString text, error;
        const QImage image = chatImage(html, text, error);
        CHECK(error.isEmpty());
        CHECK(text == QString::fromUtf8("a <b> & \"\xc3\xa4\"\nsecond :)\n"));
        CHECK(image.size() == QSize(600, 300)); // own size, not enlarged
        CHECK(image.pixel(10, 10) == qRgb(0x4e, 0x79, 0xa7));
        CHECK(image.pixel(590, 10) == qRgb(255, 255, 255));
        CHECK(chatImage(luaDrawingToChatHtml(d, QString(), 31000), text, error).size() == QSize(600, 300));
        CHECK(text.isEmpty() && error.isEmpty());
        CHECK(luaDrawingToChatHtml(d, QString(), 100).isEmpty()); // cannot fit
        CHECK(luaDrawingToChatHtml(LuaDrawing(), QString(), 31000).isEmpty());
    }
    // too detailed at its own size: smaller, same shape
    CHECK(run(L, canvas, "canvas.size(1000, 500) math.randomseed(1) for i = 1, 3000 do "
                         "local x, y = math.random(0, 1000), math.random(0, 500) "
                         "canvas.line(x, y, x + 20, y + 15, string.format('#%06x', math.random(0, 0xffffff)), 2) end").isEmpty());
    {
        QString text, error;
        const QByteArray html = luaDrawingToChatHtml(canvas.take(), QString(), 31000);
        CHECK(!html.isEmpty() && html.size() <= 31000);
        const QImage image = chatImage(html, text, error);
        CHECK(image.width() >= 200 && image.width() < 1000);
        CHECK(qAbs(image.width() - 2 * image.height()) <= 1);
    }

    lua_close(L);
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
