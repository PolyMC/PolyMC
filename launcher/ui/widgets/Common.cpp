#include "Common.h"

#include <QFontMetrics>
#include <QString>

// Origin: Qt
// More specifically, this is a trimmed down version on the algorithm in:
// https://code.woboq.org/qt5/qtbase/src/widgets/styles/qcommonstyle.cpp.html#846
QStringList viewItemTextLayout(QTextLayout& layout, QSize bounds,
                               qreal& height)
{
    QStringList result;
    height = 0;

    const QFontMetrics font_metrics{layout.font()};

    layout.beginLayout();

    const QString text = layout.text();
    while (true)
    {
        QTextLine line = layout.createLine();

        if (!line.isValid())
        {
            break;
        }
        if (line.textLength() == 0)
        {
            break;
        }

        line.setLineWidth(bounds.width());
        height += line.height();

        // If the *next* line has enough space to be drawn, then we don't need
        // to elide this line.
        if (height + font_metrics.lineSpacing() < bounds.height())
        {
            result.append(text.mid(line.textStart(), line.textLength()));
        }
        else
        {
            // Otherwise, if *this* line has enough space to be drawn, draw it
            // elided.
            if (height < bounds.height())
            {
                result.append(font_metrics.elidedText(
                    text.mid(line.textStart()), Qt::ElideRight,
                    bounds.width()));
            }
            // And end it here, since we know there's not enough space to draw
            // the next line.
            break;
        }
    }

    layout.endLayout();

    return result;
}
