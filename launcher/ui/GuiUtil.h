#pragma once

#include <QFont>
#include <QString>
#include <QStringList>
#include <QWidget>

namespace GuiUtil
{
QFont consoleFont();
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
