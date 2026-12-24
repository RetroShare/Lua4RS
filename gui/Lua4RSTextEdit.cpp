#include <utility>

#include <QVariant>
#include <QEvent>
#include <QHelpEvent>
#include <QMouseEvent>
#include <QStyle>
#include <QToolTip>
#include <QFontDatabase>
#include <QPainter>
#include <QPaintEvent>
#include <QTextBlock>

#include "Lua4RSTextEdit.h"

Lua4RSTextEdit::Lua4RSTextEdit(QWidget *parent) :
	QPlainTextEdit(parent)
{
    setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    _lineNumberArea = new QWidget(this);
    _lineNumberArea->setObjectName("lineNumberArea");
    _lineNumberArea->installEventFilter(this);
    _lineNumberArea->setMouseTracking(true); // hand cursor on marks
    connect(this, &QPlainTextEdit::blockCountChanged, this, [this]() {
        updateLineNumberArea();
    });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& rect, int dy) {
        if(dy) _lineNumberArea->scroll(0, dy);
        else _lineNumberArea->update(0, rect.y(), _lineNumberArea->width(), rect.height());
    });
    updateLineNumberArea();
    _highlighter = new QLuaSyntaxHighlighter(document(), palette());
}

void Lua4RSTextEdit::updateLineNumberArea()
{
    if(!_lineNumberArea) return;
    const int digits = QString::number(blockCount()).size();
    const int width = 12 + digits * fontMetrics().horizontalAdvance(QLatin1Char('9'))
                    + (_marks.isEmpty() ? 0 : fontMetrics().height());
    setViewportMargins(width, 0, 0, 0);
    _lineNumberArea->setGeometry(contentsRect().left(), viewport()->geometry().top(),
                                 width, viewport()->height());
    _lineNumberArea->update();
}

void Lua4RSTextEdit::resizeEvent(QResizeEvent* event)
{
    QPlainTextEdit::resizeEvent(event);
    updateLineNumberArea();
}

bool Lua4RSTextEdit::eventFilter(QObject* watched, QEvent* event)
{
    if(watched == _lineNumberArea && event->type() == QEvent::Paint)
    {
        paintLineNumbers(static_cast<QPaintEvent*>(event));
        return true;
    }
    if(watched == _lineNumberArea && event->type() == QEvent::MouseMove)
    {
        const int line = markedLineAt(static_cast<QMouseEvent*>(event)->pos().y());
        const bool clickable = line >= 0 && _marks.value(line).state == LineMark::State::Available;
        _lineNumberArea->setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }
    if(watched == _lineNumberArea && event->type() == QEvent::MouseButtonRelease)
    {
        const auto mouse = static_cast<QMouseEvent*>(event);
        const int line = markedLineAt(mouse->pos().y());
        if(mouse->button() == Qt::LeftButton && line >= 0 && _marks.value(line).state == LineMark::State::Available
           && _lineNumberArea->rect().contains(mouse->pos()))
            emit lineMarkClicked(line);
        return true;
    }
    if(watched == _lineNumberArea && event->type() == QEvent::ToolTip)
    {
        const auto help = static_cast<QHelpEvent*>(event);
        const int line = markedLineAt(help->pos().y());
        if(line >= 0) QToolTip::showText(help->globalPos(), _marks.value(line).tip, _lineNumberArea);
        else QToolTip::hideText();
        return true;
    }
    return QPlainTextEdit::eventFilter(watched, event);
}

void Lua4RSTextEdit::setLineMarks(const QMap<int, LineMark>& marks)
{
    _marks = marks;
    updateLineNumberArea();
}

int Lua4RSTextEdit::markedLineAt(int y) const
{
    if(_marks.isEmpty()) return -1;
    for(QTextBlock block = firstVisibleBlock(); block.isValid(); block = block.next())
    {
        const QRectF rect = blockBoundingGeometry(block).translated(contentOffset());
        if(rect.top() > y) break;
        if(y < rect.bottom()) return _marks.contains(block.blockNumber()) ? block.blockNumber() : -1;
    }
    return -1;
}

void Lua4RSTextEdit::paintLineMark(QPainter& painter, const QRectF& rect, LineMark::State state)
{
    if(state == LineMark::State::Invalid)
    {
        style()->standardIcon(QStyle::SP_MessageBoxWarning).paint(&painter, rect.toAlignedRect());
        return;
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const QPointF c = rect.center();
    const qreal r = rect.width() * 0.42;
    const bool active = state == LineMark::State::Active;
    const QColor color = active ? QColor("#218b46") : viewport()->palette().color(QPalette::Text);
    painter.setPen(QPen(color, qMax(1.0, r / 5)));
    painter.setBrush(active ? QBrush(color) : QBrush(Qt::NoBrush));
    painter.drawEllipse(c, r, r);
    if(active) // check mark
    {
        painter.setPen(QPen(Qt::white, qMax(1.2, r / 3.5)));
        painter.drawPolyline(QPolygonF({ c + QPointF(-r * 0.5, 0), c + QPointF(-r * 0.1, r * 0.4), c + QPointF(r * 0.5, -r * 0.4) }));
    }
    else // plus
    {
        painter.drawLine(c - QPointF(r * 0.5, 0), c + QPointF(r * 0.5, 0));
        painter.drawLine(c - QPointF(0, r * 0.5), c + QPointF(0, r * 0.5));
    }
    painter.restore();
}

void Lua4RSTextEdit::paintLineNumbers(QPaintEvent* event)
{
    QPainter painter(_lineNumberArea);
    // Stylesheets may set Base/Text but leave AlternateBase at its light default.
    // Use the editor's matching background/text pair for the gutter as well.
    const QPalette editorPalette = viewport()->palette();
    painter.fillRect(event->rect(), editorPalette.color(QPalette::Base));
    painter.setFont(font());
    painter.setPen(editorPalette.color(QPalette::Text));
    QTextBlock block = firstVisibleBlock();
    while(block.isValid())
    {
        const qreal top = blockBoundingGeometry(block).translated(contentOffset()).top();
        if(top > event->rect().bottom()) break;
        if(block.isVisible() && top + blockBoundingRect(block).height() >= event->rect().top())
        {
            painter.drawText(0, qRound(top), _lineNumberArea->width() - 6,
                             fontMetrics().height(), Qt::AlignRight,
                             QString::number(block.blockNumber() + 1));
            const auto mark = _marks.constFind(block.blockNumber());
            if(mark != _marks.constEnd())
            {
                const qreal size = fontMetrics().height() - 2;
                paintLineMark(painter, QRectF(2, qRound(top) + 1, size, size), mark->state);
            }
        }
        block = block.next();
    }
}

void Lua4RSTextEdit::changeEvent(QEvent* event)
{
    QPlainTextEdit::changeEvent(event);
    if(event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
       || event->type() == QEvent::PaletteChange)
        updateLineNumberArea();
    if(event->type() == QEvent::PaletteChange)
    {
        delete _highlighter;
        _highlighter = new QLuaSyntaxHighlighter(document(), palette());
        _highlighter->rehighlight();
    }
}

QLuaSyntaxHighlighter::QLuaSyntaxHighlighter(QTextDocument *document, const QPalette& palette) :
	QSyntaxHighlighter(document)
{
	HighlightingRule rule;
    const bool dark = palette.color(QPalette::Base).lightness() < 128;

	// special words
	QTextCharFormat keywordFormat;
	keywordFormat.setForeground(dark ? QColor("#93c5fd") : QColor("#1e40af"));
	keywordFormat.setFontWeight(QFont::Bold);
	QStringList keywordPatterns;
	keywordPatterns	<< "\\btrue\\b"		<< "\\bfalse\\b"	<< "\\bnil\\b"
					<< "\\bif\\b"		<< "\\bthen\\b"		<< "\\belse\\b"		<< "\\belseif\\b"
					<< "\\bfor\\b"		<< "\\bbreak\\b"	<< "\\bend\\b"
					<< "\\buntil\\b"	<< "\\bwhile\\b"	<< "\\bdo\\b"
					<< "\\bfunction\\b"	<< "\\bin\\b"		<< "\\blocal\\b"
					<< "\\brepeat\\b"	<< "\\breturn\\b";

	for (const QString &pattern : std::as_const(keywordPatterns)) {
		rule.pattern = QRegularExpression(pattern);
		rule.format = keywordFormat;
		_highlightingRules.append(rule);
	}

	// operators
	QTextCharFormat operatorFormat;
	operatorFormat.setForeground(palette.color(QPalette::Text));
	operatorFormat.setFontWeight(QFont::Bold);
	QStringList operatorPatterns;
	operatorPatterns << "\\band\\b"	<< "\\bnot\\b" << "\\bor\\b"
					 << "\\+" << "\\-"
					 << "\\*" << "\\/"
					 << "\\<" << "\\<\\="
					 << "\\>" << "\\>\\="
					 << "\\=\\=" << "\\~\\=" << "\\="
					 << "\\^" << "\\.\\."
					 << "\\#";

	for (const QString &pattern : std::as_const(operatorPatterns)) {
		rule.pattern = QRegularExpression(pattern);
		rule.format = operatorFormat;
		_highlightingRules.append(rule);
	}

	// numbers
	QTextCharFormat numberFormat;
	numberFormat.setForeground(dark ? QColor("#d8b4fe") : QColor("#7e22ce"));
	rule.pattern = QRegularExpression("[0-9]+");
	rule.format = numberFormat;
	_highlightingRules.append(rule);

	// functions
	QTextCharFormat functionFormat;
	functionFormat.setForeground(dark ? QColor("#67e8f9") : QColor("#0369a1"));
	rule.pattern = QRegularExpression("\\b[A-Za-z0-9_]+(?=\\()");
	rule.format = functionFormat;
	_highlightingRules.append(rule);

	// namespaces
	QTextCharFormat namespaceFormat;
	namespaceFormat.setForeground(dark ? QColor("#c4b5fd") : QColor("#6d28d9"));
	rule.pattern = QRegularExpression("\\b(?=(.*[a-z]))[A-Za-z0-9_]+(?=\\.)");
	rule.format = namespaceFormat;
	_highlightingRules.append(rule);

	// quotations - add at the end! (but before comments)
	QTextCharFormat quotationFormat;
	quotationFormat.setForeground(dark ? QColor("#fcd34d") : QColor("#854d0e"));
	rule.pattern = QRegularExpression("\".*\"");
	rule.pattern.setPatternOptions(QRegularExpression::InvertedGreedinessOption);
	rule.format = quotationFormat;
	_highlightingRules.append(rule);
	rule.pattern = QRegularExpression("'.*'");
	rule.pattern.setPatternOptions(QRegularExpression::InvertedGreedinessOption);
	rule.format = quotationFormat;
	_highlightingRules.append(rule);

	// comments - add at the end!
	// single line
	QTextCharFormat singleLineCommentFormat;
	singleLineCommentFormat.setForeground(dark ? QColor("#86efac") : QColor("#166534"));
	rule.pattern = QRegularExpression("--[^\n]*");
	rule.format = singleLineCommentFormat;
	_highlightingRules.append(rule);

	// multi lines
	_commentStartExpression = QRegularExpression("--\\[\\[");
	_commentEndExpression = QRegularExpression("\\]\\]");
	_multiLineCommentFormat.setForeground(dark ? QColor("#86efac") : QColor("#166534"));
	_multiLineCommentFormat.setFontItalic(true);

}

void QLuaSyntaxHighlighter::highlightBlock(const QString &text)
{
	for (const HighlightingRule &rule : std::as_const(_highlightingRules)) {
		auto matches = rule.pattern.globalMatch(text);
		while (matches.hasNext()) {
			const auto match = matches.next();
			setFormat(match.capturedStart(), match.capturedLength(), rule.format);
		}
	}
	setCurrentBlockState(0);

	int startIndex = 0;
	if (previousBlockState() != 1)
		startIndex = _commentStartExpression.match(text).capturedStart();

	while (startIndex >= 0) {
		const auto endMatch = _commentEndExpression.match(text, startIndex);
		int endIndex = endMatch.capturedStart();
		int commentLength;
		if (endIndex == -1) {
			setCurrentBlockState(1);
			commentLength = text.length() - startIndex;
		} else {
			commentLength = endIndex - startIndex
					+ endMatch.capturedLength();
		}
		setFormat(startIndex, commentLength, _multiLineCommentFormat);
		startIndex = _commentStartExpression.match(text, startIndex + commentLength).capturedStart();
	}
}
