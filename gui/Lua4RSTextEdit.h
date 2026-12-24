#ifndef LUA4RSTEXTEDIT_H
#define LUA4RSTEXTEDIT_H

#include <QMap>
#include <QPlainTextEdit>
#include <QPalette>

class QLuaSyntaxHighlighter;

class Lua4RSTextEdit : public QPlainTextEdit
{
    Q_OBJECT
public:
    // Icon next to the line number.
    struct LineMark
    {
        enum class State { Active, Available, Invalid } state;
        QString tip;
    };
	explicit Lua4RSTextEdit(QWidget *parent = 0);
	~Lua4RSTextEdit() {}
    void setLineMarks(const QMap<int, LineMark>& marks); // key: 0-based line
signals:
    void lineMarkClicked(int line);
protected:
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    void updateLineNumberArea();
    void paintLineNumbers(QPaintEvent* event);
    void paintLineMark(QPainter& painter, const QRectF& rect, LineMark::State state);
    int markedLineAt(int y) const; // -1 if that line has no mark
    QMap<int, LineMark> _marks;
    QWidget* _lineNumberArea = nullptr;
    QLuaSyntaxHighlighter* _highlighter = nullptr;
};

#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <QRegularExpression>
#include <QVector>

class QLuaSyntaxHighlighter : public QSyntaxHighlighter
{
	Q_OBJECT
public:
	explicit QLuaSyntaxHighlighter(QTextDocument *document, const QPalette& palette);
	~QLuaSyntaxHighlighter() {}

protected:
	void highlightBlock(const QString &text);

	struct HighlightingRule
	{
		QRegularExpression pattern;
		QTextCharFormat format;
	};
	QVector<HighlightingRule> _highlightingRules;

	QRegularExpression _commentStartExpression;
	QRegularExpression _commentEndExpression;
	QTextCharFormat _multiLineCommentFormat;
	HighlightingRule _singleLineComment;
};

#endif // LUA4RSTEXTEDIT_H
