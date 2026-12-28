// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "OledStyle.h"

#include "ThemeUtils.h"

#include <QColor>
#include <QMainWindow>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QProxyStyle>
#include <QRect>
#include <QStyleFactory>
#include <QStyleOption>
#include <QStyleOptionButton>
#include <QStyleOptionComboBox>
#include <QStyleOptionFrame>
#include <QStyleOptionGroupBox>
#include <QStyleOptionHeader>
#include <QStyleOptionProgressBar>
#include <QStyleOptionSlider>
#include <QStyleOptionSpinBox>
#include <QStyleOptionTab>
#include <QStyleOptionTabWidgetFrame>
#include <QStyleOptionToolBar>
#include <QStyleOptionToolButton>
#include <QWidget>

using namespace Qt::StringLiterals;

namespace OledStyle
{
namespace
{
constexpr QColor k_oled_button_bg(18, 18, 18);
constexpr QColor k_oled_text(242, 242, 242);
constexpr QColor k_oled_divider(28, 28, 28);

// QFusionStyle computes borders via Window.darker(140) and checkbox borders via
// outline.lighter(240). Passing this synthetic Window color only to
// outline-deriving primitives yields crisp #282828 hairlines and #606060
// checkbox outlines without tinting actual widget surfaces.
constexpr QColor k_fusion_outline_driver(56, 56, 56);
constexpr QColor k_fusion_menu_base(14, 14, 14);
constexpr QColor k_fusion_menu_outline_driver(60, 60, 60);

/// Thin proxy over QWindows11Style that preserves the unset resolveMask bits
/// for Button and ButtonText so WinUI 3's native translucent white control
/// surfaces and auto-raise toolbar buttons work cleanly over pure #000000
/// Window/Base in both active and inactive windows.
class OledWin11ProxyStyle : public QProxyStyle
{
public:
    explicit OledWin11ProxyStyle(QStyle* base) : QProxyStyle(base)
    {
    }

    void polish(QPalette& palette) override
    {
        const auto original_mask = palette.resolveMask();
        QProxyStyle::polish(palette);
        if (ThemeUtils::isHighContrast())
        {
            return;
        }
        palette.setColor(QPalette::Active, QPalette::Button, k_oled_button_bg);
        palette.setColor(QPalette::Inactive, QPalette::Button,
                         k_oled_button_bg);
        palette.setColor(QPalette::Disabled, QPalette::Button,
                         QColor(10, 10, 10));
        palette.setColor(QPalette::Active, QPalette::ButtonText, k_oled_text);
        palette.setColor(QPalette::Inactive, QPalette::ButtonText, k_oled_text);
        palette.setColor(QPalette::Disabled, QPalette::ButtonText,
                         QColor(110, 110, 110));
        palette.setResolveMask(original_mask);
    }
};

/// Proxy over QFusionStyle that keeps true #000000 widget surfaces while
/// supplying a non-zero outline driver to Fusion's border-deriving primitives
/// so frames, inputs, checkboxes, menus, and buttons remain crisp on OLED.
class OledFusionStyle : public QProxyStyle
{
public:
    explicit OledFusionStyle(QStyle* base) : QProxyStyle(base)
    {
    }

    void drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                       QPainter* painter,
                       const QWidget* widget = nullptr) const override
    {
        if (!option || ThemeUtils::isHighContrast())
        {
            QProxyStyle::drawPrimitive(element, option, painter, widget);
            return;
        }

        switch (element)
        {
            case PE_PanelMenu:
            {
                QStyleOption copy(*option);
                copy.palette.setColor(QPalette::All, QPalette::Base,
                                      k_fusion_menu_base);
                copy.palette.setColor(QPalette::All, QPalette::Window,
                                      k_fusion_menu_outline_driver);
                QProxyStyle::drawPrimitive(element, &copy, painter, widget);
                return;
            }
            case PE_Frame:
            case PE_FrameLineEdit:
            case PE_FrameGroupBox:
                if (drawPrimitiveWithOutline<QStyleOptionFrame>(
                        element, option, painter, widget))
                {
                    return;
                }
                break;
            case PE_FrameTabWidget:
                if (drawPrimitiveWithOutline<QStyleOptionTabWidgetFrame>(
                        element, option, painter, widget))
                {
                    return;
                }
                break;
            case PE_PanelButtonCommand:
            case PE_FrameDefaultButton:
            case PE_IndicatorCheckBox:
            case PE_IndicatorRadioButton:
                if (drawPrimitiveWithOutline<QStyleOptionButton>(
                        element, option, painter, widget))
                {
                    return;
                }
                break;
            case PE_PanelButtonTool:
                if (drawPrimitiveWithOutline<QStyleOptionToolButton>(
                        element, option, painter, widget))
                {
                    return;
                }
                break;
            case PE_FrameMenu:
            case PE_FrameWindow:
            case PE_IndicatorToolBarSeparator:
                break;
            default:
                QProxyStyle::drawPrimitive(element, option, painter, widget);
                return;
        }

        QStyleOption copy(*option);
        copy.palette.setColor(QPalette::All, QPalette::Window,
                              k_fusion_outline_driver);
        QProxyStyle::drawPrimitive(element, &copy, painter, widget);
    }

    void drawControl(ControlElement element, const QStyleOption* option,
                     QPainter* painter,
                     const QWidget* widget = nullptr) const override
    {
        if (!option || ThemeUtils::isHighContrast())
        {
            QProxyStyle::drawControl(element, option, painter, widget);
            return;
        }

        if (element == CE_ToolBar)
        {
            if (const auto* toolbar =
                    qstyleoption_cast<const QStyleOptionToolBar*>(option))
            {
                const QRect& rect = option->rect;
                painter->fillRect(rect, option->palette.window());
                if (widget &&
                    qobject_cast<const QMainWindow*>(widget->parentWidget()))
                {
                    painter->save();
                    painter->setPen(QPen(k_oled_divider, 1.0));
                    switch (toolbar->toolBarArea)
                    {
                        case Qt::TopToolBarArea:
                            painter->drawLine(rect.bottomLeft(),
                                              rect.bottomRight());
                            break;
                        case Qt::BottomToolBarArea:
                            painter->drawLine(rect.topLeft(), rect.topRight());
                            break;
                        case Qt::LeftToolBarArea:
                            painter->drawLine(rect.topRight(),
                                              rect.bottomRight());
                            break;
                        case Qt::RightToolBarArea:
                            painter->drawLine(rect.topLeft(),
                                              rect.bottomLeft());
                            break;
                        default:
                            break;
                    }
                    painter->restore();
                }
                return;
            }
        }

        if (element == CE_TabBarTabShape)
        {
            if (const auto* tab =
                    qstyleoption_cast<const QStyleOptionTab*>(option))
            {
                QStyleOptionTab copy(*tab);
                const QColor window_driver =
                    (tab->features & QStyleOptionTab::HasFrame)
                        ? k_fusion_outline_driver
                        : k_oled_button_bg;
                copy.palette.setColor(QPalette::All, QPalette::Window,
                                      window_driver);
                QProxyStyle::drawControl(element, &copy, painter, widget);
                return;
            }
        }

        if (element == CE_HeaderSection &&
            drawControlWithOutline<QStyleOptionHeader>(element, option, painter,
                                                       widget))
        {
            return;
        }

        if (element == CE_ProgressBarGroove &&
            drawControlWithOutline<QStyleOptionProgressBar>(element, option,
                                                            painter, widget))
        {
            return;
        }

        QProxyStyle::drawControl(element, option, painter, widget);
    }

    void drawComplexControl(ComplexControl control,
                            const QStyleOptionComplex* option,
                            QPainter* painter,
                            const QWidget* widget = nullptr) const override
    {
        if (!option || ThemeUtils::isHighContrast())
        {
            QProxyStyle::drawComplexControl(control, option, painter, widget);
            return;
        }

        switch (control)
        {
            case CC_ComboBox:
                if (drawComplexWithOutline<QStyleOptionComboBox>(
                        control, option, painter, widget))
                {
                    return;
                }
                break;
            case CC_SpinBox:
                if (drawComplexWithOutline<QStyleOptionSpinBox>(
                        control, option, painter, widget))
                {
                    return;
                }
                break;
            case CC_Slider:
                if (drawComplexWithOutline<QStyleOptionSlider>(
                        control, option, painter, widget))
                {
                    return;
                }
                break;
            case CC_GroupBox:
                if (drawComplexWithOutline<QStyleOptionGroupBox>(
                        control, option, painter, widget))
                {
                    return;
                }
                break;
            case CC_ScrollBar:
            {
                // Keep the scrollbar groove pure #000000 (do not raise Window)
                // and add a subtle 1px divider on the inner edge.
                QProxyStyle::drawComplexControl(control, option, painter,
                                                widget);
                if (const auto* bar =
                        qstyleoption_cast<const QStyleOptionSlider*>(option))
                {
                    painter->save();
                    painter->setPen(QPen(k_oled_divider, 1.0));
                    if (bar->orientation == Qt::Horizontal)
                    {
                        painter->drawLine(option->rect.topLeft(),
                                          option->rect.topRight());
                    }
                    else
                    {
                        painter->drawLine(option->rect.topLeft(),
                                          option->rect.bottomLeft());
                    }
                    painter->restore();
                }
                return;
            }
            default:
                break;
        }

        QProxyStyle::drawComplexControl(control, option, painter, widget);
    }

private:
    template <typename OptionType>
    bool drawPrimitiveWithOutline(PrimitiveElement element,
                                  const QStyleOption* option, QPainter* painter,
                                  const QWidget* widget) const
    {
        if (const auto* typed = qstyleoption_cast<const OptionType*>(option))
        {
            OptionType copy(*typed);
            copy.palette.setColor(QPalette::All, QPalette::Window,
                                  k_fusion_outline_driver);
            QProxyStyle::drawPrimitive(element, &copy, painter, widget);
            return true;
        }
        return false;
    }

    template <typename OptionType>
    bool drawControlWithOutline(ControlElement element,
                                const QStyleOption* option, QPainter* painter,
                                const QWidget* widget) const
    {
        if (const auto* typed = qstyleoption_cast<const OptionType*>(option))
        {
            OptionType copy(*typed);
            copy.palette.setColor(QPalette::All, QPalette::Window,
                                  k_fusion_outline_driver);
            QProxyStyle::drawControl(element, &copy, painter, widget);
            return true;
        }
        return false;
    }

    template <typename OptionType>
    bool drawComplexWithOutline(ComplexControl control,
                                const QStyleOptionComplex* option,
                                QPainter* painter, const QWidget* widget) const
    {
        if (const auto* typed = qstyleoption_cast<const OptionType*>(option))
        {
            OptionType copy(*typed);
            copy.palette.setColor(QPalette::All, QPalette::Window,
                                  k_fusion_outline_driver);
            QProxyStyle::drawComplexControl(control, &copy, painter, widget);
            return true;
        }
        return false;
    }
};
}  // namespace

QStyle* create(bool win11)
{
    if (win11)
    {
        if (QStyle* base = QStyleFactory::create(u"windows11"_s))
        {
            return new OledWin11ProxyStyle(base);
        }
    }
    QStyle* fusion = QStyleFactory::create(u"Fusion"_s);
    if (!fusion)
    {
        return nullptr;
    }
    return new OledFusionStyle(fusion);
}

}  // namespace OledStyle
