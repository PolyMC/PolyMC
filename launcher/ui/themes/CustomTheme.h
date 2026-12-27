#pragma once

#include "ITheme.h"

class CustomTheme : public ITheme
{
public:
    CustomTheme(ITheme* base, const QString& folder);
    virtual ~CustomTheme()
    {
    }

    QString id() override;
    QString name() override;
    bool hasStyleSheet() override;
    QString appStyleSheet() override;
    bool hasColorScheme() override;
    QPalette colorScheme() override;
    double fadeAmount() override;
    QColor fadeColor() override;
    Qt::ColorScheme themeColorScheme() override;
    QString qtTheme() override;
    QStringList searchPaths() override;

private: /* data */
    QPalette m_palette;
    QColor m_fade_color;
    double m_fade_amount = 0.0;
    QString m_style_sheet;
    QString m_name;
    QString m_id;
    QString m_widgets;
};
