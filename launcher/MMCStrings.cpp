#include "MMCStrings.h"

#include <QCollator>
#include <QLocale>

namespace
{
QCollator makeCollator(Qt::CaseSensitivity sensitivity)
{
    QLocale locale = QLocale().collation();
    if (locale.language() == QLocale::C)
    {
        locale = QLocale(QLocale::English, QLocale::UnitedStates);
    }
    QCollator collator(locale);
    collator.setNumericMode(true);
    collator.setCaseSensitivity(sensitivity);
    return collator;
}
}  // namespace

int Strings::naturalCompare(const QString& s1, const QString& s2,
                            Qt::CaseSensitivity cs)
{
    if (cs == Qt::CaseSensitive)
    {
        thread_local const QCollator collator = makeCollator(Qt::CaseSensitive);
        return collator.compare(s1, s2);
    }
    thread_local const QCollator collator = makeCollator(Qt::CaseInsensitive);
    return collator.compare(s1, s2);
}
