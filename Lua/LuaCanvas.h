#ifndef LUA_CANVAS_H
#define LUA_CANVAS_H

#include <QMetaType>
#include <QPolygonF>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVector>
#include <QColor>

struct lua_State;

// One drawing command of a script (Lua: canvas.*). Plain values only: a run
// fills the list on the Lua worker, the GUI replays it (paintLuaDrawing).
struct LuaCanvasCommand
{
    enum Type { Line, Rect, Pie, Polygon, Text };

    Type type = Line;
    QRgb color = 0;
    QPolygonF points;      // Line: 2 points, Polygon: 3..kMaxPoints
    QRectF rect;           // Rect; Pie: bounding box of the circle
    qreal width = 1;       // Line
    qreal start = 0;       // Pie, degrees (Qt: 0 = 3 o'clock, counter-clockwise)
    qreal span = 0;        // Pie, degrees
    QPointF at;            // Text: anchor (x, vertical centre of the line)
    QString text;          // Text, drawn literally
    qreal size = 12;       // Text: pixel size in drawing units
    int align = 0;         // Text: Qt::AlignLeft / AlignHCenter / AlignRight
    qreal angle = 0;       // Text: degrees clockwise around the anchor
};

// The picture of one script: logical size and commands, scaled by the GUI.
struct LuaDrawing
{
    QSizeF size;
    QVector<LuaCanvasCommand> commands;
};
Q_DECLARE_METATYPE(LuaDrawing)

// Collects the canvas commands of one run (Lua worker only, no locking). Each
// run starts empty at the default size; LuaCore publishes the drawing after a
// successful run that called a canvas function (used()).
class LuaCanvas
{
public:
    static const int kDefaultWidth = 400;
    static const int kDefaultHeight = 300;
    static const int kMinSize = 10;
    static const int kMaxSize = 4096;
    static const int kMaxCoordinate = 10000; // coordinates and radius, both signs
    static const int kMaxCommands = 5000;    // a polygon counts one per point
    static const int kMaxPoints = 100;       // per polygon
    static const int kMaxText = 200;         // characters per text
    static const int kMaxTextSize = 500;
    static const int kMaxWidth = 100;

    void begin();                // before a run: empty, default size
    bool used() const { return _used; }
    LuaDrawing take();           // after a run: the drawing, then empty again
    const LuaDrawing& drawing() const { return _drawing; } // as drawn so far
    static LuaCanvas* from(lua_State* L); // canvas of this state, else a Lua error

    static void install(lua_State* L, LuaCanvas* canvas);
    static int luaSize(lua_State* L);
    static int luaClear(lua_State* L);
    static int luaLine(lua_State* L);
    static int luaRect(lua_State* L);
    static int luaPie(lua_State* L);
    static int luaPolygon(lua_State* L);
    static int luaText(lua_State* L);

private:
    // Returns false if the budget is exhausted; then nothing is added.
    bool add(LuaCanvasCommand&& command, int cost);

    LuaDrawing _drawing;
    int _cost = 0;
    bool _used = false;
};

#endif // LUA_CANVAS_H
