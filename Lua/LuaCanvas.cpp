#include "LuaCanvas.h"

#include <utility>

#include <lua.hpp>

// Lua errors longjmp over C++ frames (Lua is built as C). Every binding
// therefore reads and checks all arguments into plain C values first, and only
// then builds Qt objects, after the last point where an error can be raised.

namespace {
char registryKey;

// Argument i as a number in [lo, hi] (NaN and infinity fail), else a Lua error.
double number(lua_State* L, int i, int lo, int hi)
{
    const lua_Number value = luaL_checknumber(L, i);
    if(!(value >= lo && value <= hi))
        luaL_argerror(L, i, lua_pushfstring(L, "number must be between %d and %d", lo, hi));
    return double(value);
}

double optNumber(lua_State* L, int i, double fallback, int lo, int hi)
{
    return lua_isnoneornil(L, i) ? fallback : number(L, i, lo, hi);
}

int hexDigit(char c)
{
    if(c >= '0' && c <= '9') return c - '0';
    if(c >= 'a' && c <= 'f') return c - 'a' + 10;
    if(c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// "#rrggbb" -> opaque QRgb, else a Lua error.
QRgb color(lua_State* L, int i)
{
    size_t length = 0;
    const char* text = luaL_checklstring(L, i, &length);
    unsigned value = 0;
    bool valid = length == 7 && text[0] == '#';
    for(size_t k = 1; valid && k < 7; ++k)
    {
        const int digit = hexDigit(text[k]);
        valid = digit >= 0;
        value = value * 16 + unsigned(digit < 0 ? 0 : digit);
    }
    if(!valid) luaL_argerror(L, i, "color must be a string \"#rrggbb\"");
    return 0xff000000u | value;
}

// Characters (code points) of UTF-8 text: continuation bytes do not count.
size_t characters(const char* text, size_t length)
{
    size_t count = 0;
    for(size_t k = 0; k < length; ++k)
        if((static_cast<unsigned char>(text[k]) & 0xc0) != 0x80) ++count;
    return count;
}

const int C = LuaCanvas::kMaxCoordinate;
}

void LuaCanvas::begin()
{
    _drawing = LuaDrawing();
    _drawing.size = QSizeF(kDefaultWidth, kDefaultHeight);
    _cost = 0;
    _used = false;
}

LuaDrawing LuaCanvas::take()
{
    LuaDrawing drawing = std::move(_drawing);
    begin();
    return drawing;
}

void LuaCanvas::install(lua_State* L, LuaCanvas* canvas)
{
    lua_pushlightuserdata(L, canvas);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &registryKey);
}

LuaCanvas* LuaCanvas::from(lua_State* L)
{
    lua_rawgetp(L, LUA_REGISTRYINDEX, &registryKey);
    auto canvas = static_cast<LuaCanvas*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    if(!canvas) luaL_error(L, "canvas is not available");
    return canvas;
}

bool LuaCanvas::add(LuaCanvasCommand&& command, int cost)
{
    if(_cost + cost > kMaxCommands) return false;
    _cost += cost;
    _used = true;
    _drawing.commands.append(std::move(command));
    return true;
}

// Raised before any Qt object exists in the calling binding.
#define LUA_CANVAS_CHECK_ROOM(L, canvas, cost) \
    if((canvas)->_cost + (cost) > kMaxCommands) \
        return luaL_error(L, "canvas is full: at most %d commands per drawing (a polygon counts one per point); " \
                             "canvas.size or canvas.clear starts over", kMaxCommands)

int LuaCanvas::luaSize(lua_State* L)
{
    LuaCanvas* canvas = from(L);
    const double width = number(L, 1, kMinSize, kMaxSize);
    const double height = number(L, 2, kMinSize, kMaxSize);
    canvas->_drawing.commands.clear();
    canvas->_drawing.size = QSizeF(width, height);
    canvas->_cost = 0;
    canvas->_used = true;
    return 0;
}

int LuaCanvas::luaClear(lua_State* L)
{
    LuaCanvas* canvas = from(L);
    const bool fill = !lua_isnoneornil(L, 1);
    const QRgb fillColor = fill ? color(L, 1) : 0;
    canvas->_drawing.commands.clear();
    canvas->_cost = 0;
    canvas->_used = true;
    if(fill)
    {
        LuaCanvasCommand command;
        command.type = LuaCanvasCommand::Rect;
        command.color = fillColor;
        command.rect = QRectF(QPointF(0, 0), canvas->_drawing.size);
        canvas->add(std::move(command), 1);
    }
    return 0;
}

int LuaCanvas::luaLine(lua_State* L)
{
    LuaCanvas* canvas = from(L);
    const double x1 = number(L, 1, -C, C), y1 = number(L, 2, -C, C);
    const double x2 = number(L, 3, -C, C), y2 = number(L, 4, -C, C);
    const QRgb lineColor = color(L, 5);
    const double width = optNumber(L, 6, 1, 0, kMaxWidth);
    LUA_CANVAS_CHECK_ROOM(L, canvas, 1);
    LuaCanvasCommand command;
    command.type = LuaCanvasCommand::Line;
    command.color = lineColor;
    command.points << QPointF(x1, y1) << QPointF(x2, y2);
    command.width = width;
    canvas->add(std::move(command), 1);
    return 0;
}

int LuaCanvas::luaRect(lua_State* L)
{
    LuaCanvas* canvas = from(L);
    const double x = number(L, 1, -C, C), y = number(L, 2, -C, C);
    const double w = number(L, 3, -C, C), h = number(L, 4, -C, C);
    const QRgb fillColor = color(L, 5);
    LUA_CANVAS_CHECK_ROOM(L, canvas, 1);
    LuaCanvasCommand command;
    command.type = LuaCanvasCommand::Rect;
    command.color = fillColor;
    command.rect = QRectF(x, y, w, h).normalized();
    canvas->add(std::move(command), 1);
    return 0;
}

int LuaCanvas::luaPie(lua_State* L)
{
    LuaCanvas* canvas = from(L);
    const double x = number(L, 1, -C, C), y = number(L, 2, -C, C);
    const double r = number(L, 3, 0, C);
    const double start = number(L, 4, -3600, 3600);
    const double span = number(L, 5, -360, 360);
    const QRgb fillColor = color(L, 6);
    LUA_CANVAS_CHECK_ROOM(L, canvas, 1);
    LuaCanvasCommand command;
    command.type = LuaCanvasCommand::Pie;
    command.color = fillColor;
    command.rect = QRectF(x - r, y - r, 2 * r, 2 * r);
    command.start = start;
    command.span = span;
    canvas->add(std::move(command), 1);
    return 0;
}

int LuaCanvas::luaPolygon(lua_State* L)
{
    LuaCanvas* canvas = from(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    // Raw access: a metatable on the table must not run code or fake a length.
    const lua_Unsigned count = lua_rawlen(L, 1);
    if(count < 6 || count > lua_Unsigned(2 * kMaxPoints) || count % 2)
        return luaL_argerror(L, 1, lua_pushfstring(L, "expected {x1, y1, x2, y2, x3, y3, ...}: "
                                                      "3 to %d points, an even count of numbers", kMaxPoints));
    double xy[2 * kMaxPoints];
    for(lua_Unsigned k = 0; k < count; ++k)
    {
        lua_rawgeti(L, 1, lua_Integer(k + 1));
        int isNumber = 0;
        const lua_Number value = lua_tonumberx(L, -1, &isNumber);
        lua_pop(L, 1);
        if(!isNumber || !(value >= -C && value <= C))
            return luaL_argerror(L, 1, lua_pushfstring(L, "element %d must be a number between %d and %d",
                                                       int(k + 1), -C, C));
        xy[k] = double(value);
    }
    const QRgb fillColor = color(L, 2);
    const int points = int(count / 2);
    LUA_CANVAS_CHECK_ROOM(L, canvas, points);
    LuaCanvasCommand command;
    command.type = LuaCanvasCommand::Polygon;
    command.color = fillColor;
    command.points.reserve(points);
    for(int k = 0; k < points; ++k) command.points << QPointF(xy[2 * k], xy[2 * k + 1]);
    canvas->add(std::move(command), points);
    return 0;
}

int LuaCanvas::luaText(lua_State* L)
{
    static const char* const alignNames[] = { "left", "center", "right", nullptr };
    LuaCanvas* canvas = from(L);
    const double x = number(L, 1, -C, C), y = number(L, 2, -C, C);
    size_t length = 0;
    const char* text = luaL_checklstring(L, 3, &length);
    // Bytes too: continuation bytes alone would count as no characters.
    if(length > size_t(4 * kMaxText) || characters(text, length) > size_t(kMaxText))
        return luaL_argerror(L, 3, lua_pushfstring(L, "text is longer than %d characters", kMaxText));
    const QRgb textColor = color(L, 4);
    const double size = optNumber(L, 5, 12, 1, kMaxTextSize);
    const int align = luaL_checkoption(L, 6, "left", alignNames);
    const double angle = optNumber(L, 7, 0, -360, 360);
    LUA_CANVAS_CHECK_ROOM(L, canvas, 1);
    LuaCanvasCommand command;
    command.type = LuaCanvasCommand::Text;
    command.color = textColor;
    command.at = QPointF(x, y);
    command.text = QString::fromUtf8(text, int(length));
    command.size = size;
    command.align = align == 0 ? Qt::AlignLeft : align == 1 ? Qt::AlignHCenter : Qt::AlignRight;
    command.angle = angle;
    canvas->add(std::move(command), 1);
    return 0;
}
