// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "SettingsWidgets.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpacerItem>
#include <QSpinBox>
#include <QStyle>
#include <QVBoxLayout>

#include <limits>

#include "Application.h"
#include "BuildConfig.h"
#include "SystemInformation.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace
{
struct NativeLibrarySpec
{
    QLatin1StringView enable_key;
    QLatin1StringView path_key;
    const char* check_text;
    const char* path_label;
    QString (*detected_path)();
    QString (*library_name)();
};

QString detectedGLFW()
{
    return APPLICATION->detectedGLFWPath();
}

QString detectedOpenAL()
{
    return APPLICATION->detectedOpenALPath();
}

QString detectedSDL()
{
    return APPLICATION->detectedSDLPath();
}

QString glfwLibraryName()
{
    return QString::fromUtf8(BuildConfig.GLFW_LIBRARY_NAME);
}

QString openalLibraryName()
{
    return QString::fromUtf8(BuildConfig.OPENAL_LIBRARY_NAME);
}

QString sdlLibraryName()
{
    return QString::fromUtf8(BuildConfig.SDL_LIBRARY_NAME);
}

constexpr NativeLibrarySpec k_native_libs[3] = {
    {"UseNativeGLFW"_L1, "CustomGLFWPath"_L1,
     QT_TRANSLATE_NOOP("NativeLibrariesWidget",
                       "Use system installation of &GLFW"),
     QT_TRANSLATE_NOOP("NativeLibrariesWidget", "GLFW library path:"),
     &detectedGLFW, &glfwLibraryName},
    {"UseNativeOpenAL"_L1, "CustomOpenALPath"_L1,
     QT_TRANSLATE_NOOP("NativeLibrariesWidget",
                       "Use system installation of &OpenAL"),
     QT_TRANSLATE_NOOP("NativeLibrariesWidget", "OpenAL library path:"),
     &detectedOpenAL, &openalLibraryName},
    {"UseNativeSDL"_L1, "CustomSDLPath"_L1,
     QT_TRANSLATE_NOOP("NativeLibrariesWidget",
                       "Use system installation of &SDL"),
     QT_TRANSLATE_NOOP("NativeLibrariesWidget", "SDL library path:"),
     &detectedSDL, &sdlLibraryName},
};
}  // namespace

GameWindowSettingsWidget::GameWindowSettingsWidget(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_maximized = new QCheckBox(this);
    layout->addWidget(m_maximized);

    auto* grid = new QGridLayout();
    m_width_label = new QLabel(this);
    m_width_spin = new QSpinBox(this);
    m_width_spin->setRange(1, 65536);
    m_width_spin->setValue(854);
    m_width_label->setBuddy(m_width_spin);

    m_height_label = new QLabel(this);
    m_height_spin = new QSpinBox(this);
    m_height_spin->setRange(1, 65536);
    m_height_spin->setValue(480);
    m_height_label->setBuddy(m_height_spin);

    grid->addWidget(m_width_label, 0, 0);
    grid->addWidget(m_width_spin, 0, 1);
    grid->addWidget(m_height_label, 1, 0);
    grid->addWidget(m_height_spin, 1, 1);
    layout->addLayout(grid);

    connect(m_maximized, &QAbstractButton::toggled, m_width_spin,
            &QWidget::setDisabled);
    connect(m_maximized, &QAbstractButton::toggled, m_height_spin,
            &QWidget::setDisabled);

    retranslate();
}

void GameWindowSettingsWidget::load(SettingsObject* settings)
{
    const bool maximized = settings->get(u"LaunchMaximized"_s).toBool();
    m_maximized->setChecked(maximized);
    m_width_spin->setDisabled(maximized);
    m_height_spin->setDisabled(maximized);
    m_width_spin->setValue(settings->get(u"MinecraftWinWidth"_s).toInt());
    m_height_spin->setValue(settings->get(u"MinecraftWinHeight"_s).toInt());
}

void GameWindowSettingsWidget::apply(SettingsObject* settings) const
{
    settings->set(u"LaunchMaximized"_s, m_maximized->isChecked());
    settings->set(u"MinecraftWinWidth"_s, m_width_spin->value());
    settings->set(u"MinecraftWinHeight"_s, m_height_spin->value());
}

void GameWindowSettingsWidget::reset(SettingsObject* settings) const
{
    settings->reset(u"LaunchMaximized"_s);
    settings->reset(u"MinecraftWinWidth"_s);
    settings->reset(u"MinecraftWinHeight"_s);
}

void GameWindowSettingsWidget::retranslate()
{
    m_maximized->setText(tr("Start Minecraft &maximized?"));
    m_width_label->setText(tr("Window &width:"));
    m_height_label->setText(tr("Window &height:"));
}

NativeLibrariesWidget::NativeLibrariesWidget(QWidget* parent) : QWidget(parent)
{
    auto* layout = new QFormLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setLabelAlignment(Qt::AlignLeading | Qt::AlignLeft |
                              Qt::AlignVCenter);

    for (size_t i = 0; i < m_entries.size(); ++i)
    {
        if (i > 0)
        {
            layout->addItem(
                new QSpacerItem(0, 6, QSizePolicy::Minimum, QSizePolicy::Fixed));
        }
        Entry& entry = m_entries[i];
        entry.check = new QCheckBox(this);
        entry.label = new QLabel(this);
        entry.path = new QLineEdit(this);
        entry.path->setEnabled(false);
        entry.label->setBuddy(entry.path);

        layout->addRow(entry.check);
        layout->addRow(entry.label, entry.path);

        connect(entry.check, &QAbstractButton::toggled, entry.path,
                &QWidget::setEnabled);
    }

    retranslate();
}

void NativeLibrariesWidget::load(SettingsObject* settings)
{
    for (size_t i = 0; i < m_entries.size(); ++i)
    {
        const NativeLibrarySpec& spec = k_native_libs[i];
        Entry& entry = m_entries[i];
        const bool enabled = settings->get(QString(spec.enable_key)).toBool();
        entry.check->setChecked(enabled);
        entry.path->setEnabled(enabled);
        entry.path->setText(
            settings->get(QString(spec.path_key)).toString().trimmed());
        const QString detected = spec.detected_path();
        entry.path->setPlaceholderText(
            detected.isEmpty()
                ? tr("Path to %1 library file").arg(spec.library_name())
                : detected);
    }
}

void NativeLibrariesWidget::apply(SettingsObject* settings) const
{
    for (size_t i = 0; i < m_entries.size(); ++i)
    {
        const NativeLibrarySpec& spec = k_native_libs[i];
        const Entry& entry = m_entries[i];
        settings->set(QString(spec.enable_key), entry.check->isChecked());
        settings->set(QString(spec.path_key), entry.path->text().trimmed());
    }
}

void NativeLibrariesWidget::reset(SettingsObject* settings) const
{
    for (const NativeLibrarySpec& spec : k_native_libs)
    {
        settings->reset(QString(spec.enable_key));
        settings->reset(QString(spec.path_key));
    }
}

void NativeLibrariesWidget::retranslate()
{
    for (size_t i = 0; i < m_entries.size(); ++i)
    {
        const NativeLibrarySpec& spec = k_native_libs[i];
        m_entries[i].check->setText(QCoreApplication::translate(
            "NativeLibrariesWidget", spec.check_text));
        m_entries[i].label->setText(QCoreApplication::translate(
            "NativeLibrariesWidget", spec.path_label));
        const QString detected = spec.detected_path();
        m_entries[i].path->setPlaceholderText(
            detected.isEmpty()
                ? tr("Path to %1 library file").arg(spec.library_name())
                : detected);
    }
}

PerformanceSettingsWidget::PerformanceSettingsWidget(QWidget* parent)
    : QWidget(parent)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    m_gamemode = new QCheckBox(this);
    m_mangohud = new QCheckBox(this);
    m_discrete_gpu = new QCheckBox(this);
    m_zink = new QCheckBox(this);

    layout->addWidget(m_gamemode);
    layout->addWidget(m_mangohud);
    layout->addWidget(m_discrete_gpu);
    layout->addWidget(m_zink);

    retranslate();
}

void PerformanceSettingsWidget::load(SettingsObject* settings)
{
    m_gamemode->setChecked(settings->get(u"EnableFeralGamemode"_s).toBool());
    m_mangohud->setChecked(settings->get(u"EnableMangoHud"_s).toBool());
    m_discrete_gpu->setChecked(settings->get(u"UseDiscreteGpu"_s).toBool());
    m_zink->setChecked(settings->get(u"UseZink"_s).toBool());

    if (!(APPLICATION->capabilities() & Application::SupportsGameMode))
    {
        m_gamemode->setDisabled(true);
        m_gamemode->setToolTip(tr(
            "Feral Interactive's GameMode could not be found on your system."));
    }
    if (!(APPLICATION->capabilities() & Application::SupportsMangoHud))
    {
        m_mangohud->setDisabled(true);
        m_mangohud->setToolTip(
            tr("MangoHud could not be found on your system."));
    }
}

void PerformanceSettingsWidget::apply(SettingsObject* settings) const
{
    settings->set(u"EnableFeralGamemode"_s, m_gamemode->isChecked());
    settings->set(u"EnableMangoHud"_s, m_mangohud->isChecked());
    settings->set(u"UseDiscreteGpu"_s, m_discrete_gpu->isChecked());
    settings->set(u"UseZink"_s, m_zink->isChecked());
}

void PerformanceSettingsWidget::reset(SettingsObject* settings) const
{
    settings->reset(u"EnableFeralGamemode"_s);
    settings->reset(u"EnableMangoHud"_s);
    settings->reset(u"UseDiscreteGpu"_s);
    settings->reset(u"UseZink"_s);
}

void PerformanceSettingsWidget::retranslate()
{
    m_gamemode->setText(tr("Enable Feral GameMode"));
    if (APPLICATION->capabilities() & Application::SupportsGameMode)
    {
        m_gamemode->setToolTip(
            tr("Enable Feral Interactive's GameMode, to potentially improve "
               "gaming performance."));
    }
    else
    {
        m_gamemode->setToolTip(tr(
            "Feral Interactive's GameMode could not be found on your system."));
    }
    m_mangohud->setText(tr("Enable MangoHud"));
    if (APPLICATION->capabilities() & Application::SupportsMangoHud)
    {
        m_mangohud->setToolTip(
            tr("Enable MangoHud's advanced performance overlay."));
    }
    else
    {
        m_mangohud->setToolTip(
            tr("MangoHud could not be found on your system."));
    }
    m_discrete_gpu->setText(tr("Use discrete GPU"));
    m_discrete_gpu->setToolTip(
        tr("Use the discrete GPU instead of the primary GPU."));
    m_zink->setText(tr("Use Zink"));
    m_zink->setToolTip(
        tr("Use Mesa's Zink driver to run OpenGL over Vulkan."));
}

MemorySettingsWidget::MemorySettingsWidget(QWidget* parent) : QWidget(parent)
{
    auto* grid = new QGridLayout(this);
    grid->setContentsMargins(0, 0, 0, 0);

    int max_memory = 65536;
    if (const auto system_memory = SystemInformation::getSystemMemoryInMiB();
        system_memory > 0)
    {
        const auto int_max =
            static_cast<uint64_t>(std::numeric_limits<int>::max());
        max_memory = static_cast<int>(qMin(system_memory, int_max));
    }

    m_min_label = new QLabel(this);
    m_min_spin = new QSpinBox(this);
    m_min_spin->setSuffix(u" MiB"_s);
    m_min_spin->setRange(1, max_memory);
    m_min_spin->setSingleStep(128);
    m_min_spin->setValue(256);
    m_min_label->setBuddy(m_min_spin);

    m_max_label = new QLabel(this);
    m_max_spin = new QSpinBox(this);
    m_max_spin->setSuffix(u" MiB"_s);
    m_max_spin->setRange(8, max_memory);
    m_max_spin->setSingleStep(128);
    m_max_spin->setValue(1024);
    m_max_label->setBuddy(m_max_spin);

    m_low_mem_warn_widget = new QWidget(this);
    auto* warn_layout = new QHBoxLayout(m_low_mem_warn_widget);
    auto* warn_icon = new QLabel(m_low_mem_warn_widget);
    warn_icon->setMinimumSize(24, 24);
    warn_icon->setPixmap(
        style()
            ->standardIcon(QStyle::SP_MessageBoxWarning, nullptr, this)
            .pixmap(QSize(24, 24), devicePixelRatioF()));
    m_low_mem_warn_label = new QLabel(m_low_mem_warn_widget);
    m_low_mem_warn_label->setWordWrap(true);
    warn_layout->addWidget(warn_icon);
    warn_layout->addWidget(m_low_mem_warn_label, 1);
    m_low_mem_warn_widget->hide();

    m_permgen_note = new QLabel(this);
    m_permgen_note->setWordWrap(true);
    m_permgen_note->hide();

    m_permgen_label = new QLabel(u"&PermGen:"_s, this);
    m_permgen_spin = new QSpinBox(this);
    m_permgen_spin->setSuffix(u" MiB"_s);
    m_permgen_spin->setRange(64, 999999999);
    m_permgen_spin->setSingleStep(8);
    m_permgen_spin->setValue(64);
    m_permgen_label->setBuddy(m_permgen_spin);

    grid->addWidget(m_min_label, 0, 0);
    grid->addWidget(m_min_spin, 0, 1);
    grid->addWidget(m_max_label, 1, 0);
    grid->addWidget(m_max_spin, 1, 1);
    grid->addWidget(m_low_mem_warn_widget, 2, 0, 1, 2);
    grid->addWidget(m_permgen_note, 3, 0, 1, 2);
    grid->addWidget(m_permgen_label, 4, 0);
    grid->addWidget(m_permgen_spin, 4, 1);

    connect(m_min_spin, &QSpinBox::editingFinished, this,
            &MemorySettingsWidget::normalizeMemory);
    connect(m_max_spin, &QSpinBox::valueChanged, this,
            &MemorySettingsWidget::updateMemoryWarning);
    connect(m_max_spin, &QSpinBox::editingFinished, this,
            &MemorySettingsWidget::normalizeMemory);

    retranslate();
    updateMemoryWarning();
}

void MemorySettingsWidget::load(SettingsObject* settings)
{
    const int min_mem = settings->get(u"MinMemAlloc"_s).toInt();
    const int max_mem = settings->get(u"MaxMemAlloc"_s).toInt();
    m_min_spin->setValue(qMin(min_mem, max_mem));
    m_max_spin->setValue(qMax(min_mem, max_mem));
    m_permgen_spin->setValue(settings->get(u"PermGen"_s).toInt());
    updateMemoryWarning();
}

void MemorySettingsWidget::apply(SettingsObject* settings) const
{
    const int min_mem = m_min_spin->value();
    const int max_mem = m_max_spin->value();
    settings->set(u"MinMemAlloc"_s, qMin(min_mem, max_mem));
    settings->set(u"MaxMemAlloc"_s, qMax(min_mem, max_mem));
    settings->set(u"PermGen"_s, m_permgen_spin->value());
}

void MemorySettingsWidget::reset(SettingsObject* settings) const
{
    settings->reset(u"MinMemAlloc"_s);
    settings->reset(u"MaxMemAlloc"_s);
    settings->reset(u"PermGen"_s);
}

void MemorySettingsWidget::setShowPermGenNote(bool show)
{
    m_show_permgen_note = show;
    m_permgen_note->setVisible(show && m_permgen_spin->isVisible());
}

void MemorySettingsWidget::setPermGenVisible(bool visible)
{
    m_permgen_spin->setVisible(visible);
    m_permgen_label->setVisible(visible);
    m_permgen_note->setVisible(m_show_permgen_note && visible);
}

bool MemorySettingsWidget::isPermGenVisible() const
{
    return !m_permgen_spin->isHidden();
}

int MemorySettingsWidget::minMemory() const
{
    return m_min_spin->value();
}

int MemorySettingsWidget::maxMemory() const
{
    return m_max_spin->value();
}

int MemorySettingsWidget::permGen() const
{
    return m_permgen_spin->value();
}

void MemorySettingsWidget::normalizeMemory()
{
    if (m_min_spin->value() > m_max_spin->value())
    {
        m_max_spin->setValue(m_min_spin->value());
    }
}

void MemorySettingsWidget::updateMemoryWarning()
{
    m_low_mem_warn_widget->setVisible(m_max_spin->value() < 1024);
}

void MemorySettingsWidget::retranslate()
{
    m_min_label->setText(tr("&Minimum memory allocation:"));
    m_min_spin->setToolTip(
        tr("The amount of memory Minecraft is started with."));
    m_max_label->setText(tr("Ma&ximum memory allocation:"));
    m_max_spin->setToolTip(
        tr("The maximum amount of memory Minecraft is allowed to use."));
    m_low_mem_warn_label->setText(
        tr("Allocating less than 1024 MiB may cause performance issues on "
           "newer versions! Use with caution."));
    m_permgen_note->setText(
        tr("Note: Permgen is set automatically by Java 8 and later"));
    m_permgen_spin->setToolTip(
        tr("The amount of memory available to store loaded Java classes."));
}

#include "moc_SettingsWidgets.cpp"
