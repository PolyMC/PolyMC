#pragma once

#include <QWidget>
#include <QString>
#include <QStringList>

namespace GuiUtil
{
QString fetchFlameKey(QWidget* parent = nullptr);
QString uploadPaste(const QString& text, QWidget* parent);
void setClipboardText(const QString& text);
QStringList BrowseForFiles(const QString& context, const QString& caption,
                           const QString& filter, const QString& path,
                           QWidget* parent);
QString BrowseForFile(const QString& context, const QString& caption,
                      const QString& filter, const QString& path,
                      QWidget* parent);
}  // namespace GuiUtil
