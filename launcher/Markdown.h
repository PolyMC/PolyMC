#pragma once

#include <QByteArrayView>
#include <QString>
#include <QStringView>

namespace Markdown
{

QString toHtml(QByteArrayView markdown);

QString lowerHtml(QStringView html);

}  // namespace Markdown
