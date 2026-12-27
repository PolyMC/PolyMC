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

#include "ModFilterDialog.h"

#include <QAbstractListModel>
#include <QApplication>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMouseEvent>
#include <QPalette>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStringView>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

#include "BaseVersionList.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "tasks/Task.h"

using namespace Qt::StringLiterals;

namespace ModFilterDetail
{

struct ListItem
{
    QString m_id;
    QString m_label;
};

struct RankedItem
{
    int m_rank = 0;
    int m_source_index = 0;
};

bool compareRankedItem(const RankedItem& left, const RankedItem& right) noexcept
{
    if (left.m_rank != right.m_rank)
    {
        return left.m_rank < right.m_rank;
    }
    return left.m_source_index < right.m_source_index;
}

bool isBoundaryChar(QChar ch) noexcept
{
    return ch.isSpace() || ch == u'.' || ch == u'-' || ch == u'_' ||
           ch == u'/' || ch == u'(';
}

int scoreCandidate(QStringView text, QStringView fullquery) noexcept
{
    if (text.compare(fullquery, Qt::CaseInsensitive) == 0)
    {
        return 0;
    }
    if (text.startsWith(fullquery, Qt::CaseInsensitive))
    {
        return 1;
    }
    const qsizetype pos = text.indexOf(fullquery, 0, Qt::CaseInsensitive);
    if (pos > 0 && isBoundaryChar(text.at(pos - 1)))
    {
        return 2;
    }
    if (pos >= 0)
    {
        return 3;
    }
    return 4;
}

int matchFilterRank(const ListItem& item, const QStringList& tokens,
                    QStringView fullquery)
{
    for (const QString& token : tokens)
    {
        const bool in_label =
            item.m_label.contains(token, Qt::CaseInsensitive);
        const bool in_id = item.m_id != item.m_label &&
                           item.m_id.contains(token, Qt::CaseInsensitive);
        if (!in_label && !in_id)
        {
            return -1;
        }
    }

    const int label_score = scoreCandidate(item.m_label, fullquery);
    if (item.m_id == item.m_label)
    {
        return label_score;
    }
    const int id_score = scoreCandidate(item.m_id, fullquery);
    return std::min(label_score, id_score);
}

class CheckListModel : public QAbstractListModel
{
    Q_OBJECT

public:
    explicit CheckListModel(bool multiselect, QObject* parent = nullptr)
        : QAbstractListModel(parent), m_multi_select(multiselect)
    {
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override
    {
        if (parent.isValid())
        {
            return 0;
        }
        return static_cast<int>(m_visible.size());
    }

    int totalCount() const noexcept
    {
        return static_cast<int>(m_items.size());
    }

    Qt::ItemFlags flags(const QModelIndex& index) const override
    {
        if (!index.isValid() || index.row() < 0 ||
            index.row() >= m_visible.size())
        {
            return Qt::NoItemFlags;
        }
        return Qt::ItemIsEnabled | Qt::ItemIsSelectable |
               Qt::ItemIsUserCheckable;
    }

    QVariant data(const QModelIndex& index,
                  int role = Qt::DisplayRole) const override
    {
        if (!index.isValid() || index.row() < 0 ||
            index.row() >= m_visible.size())
        {
            return {};
        }
        const ListItem& item = m_items.at(m_visible.at(index.row()));
        if (role == Qt::DisplayRole || role == Qt::ToolTipRole)
        {
            return item.m_label;
        }
        if (role == Qt::CheckStateRole)
        {
            return m_selected.contains(item.m_id) ? Qt::Checked : Qt::Unchecked;
        }
        if (role == Qt::UserRole)
        {
            return item.m_id;
        }
        return {};
    }

    bool setData(const QModelIndex& index, const QVariant& value,
                 int role = Qt::EditRole) override
    {
        if (role != Qt::CheckStateRole || !index.isValid() ||
            index.row() < 0 || index.row() >= m_visible.size())
        {
            return false;
        }

        const QString& id = m_items.at(m_visible.at(index.row())).m_id;
        const auto state = static_cast<Qt::CheckState>(value.toInt());
        if (state == Qt::Checked)
        {
            if (m_multi_select)
            {
                if (m_selected.contains(id))
                {
                    return false;
                }
                m_selected.append(id);
                Q_EMIT dataChanged(index, index, {Qt::CheckStateRole});
            }
            else
            {
                if (m_selected.size() == 1 && m_selected.first() == id)
                {
                    return false;
                }
                m_selected = QStringList{id};
                if (!m_visible.isEmpty())
                {
                    Q_EMIT dataChanged(this->index(0, 0),
                                       this->index(rowCount() - 1, 0),
                                       {Qt::CheckStateRole});
                }
            }
        }
        else
        {
            if (!m_selected.removeOne(id))
            {
                return false;
            }
            Q_EMIT dataChanged(index, index, {Qt::CheckStateRole});
        }

        Q_EMIT selectionChanged();
        return true;
    }

    void setItems(QList<ListItem> items, bool pinselected)
    {
        m_items = std::move(items);
        rebuildVisible(pinselected);
    }

    void setSelected(const QStringList& selected, bool pinselected)
    {
        QStringList unique;
        unique.reserve(selected.size());
        for (const QString& id : selected)
        {
            if (!id.isEmpty() && !unique.contains(id))
            {
                unique.append(id);
                if (!m_multi_select)
                {
                    break;
                }
            }
        }
        m_selected = std::move(unique);
        if (pinselected)
        {
            rebuildVisible(true);
        }
        else if (!m_visible.isEmpty())
        {
            Q_EMIT dataChanged(index(0, 0), index(rowCount() - 1, 0),
                               {Qt::CheckStateRole});
        }
    }

    void setFilterQuery(const QString& query)
    {
        const QString trimmed = query.trimmed();
        if (m_query == trimmed)
        {
            return;
        }
        m_query = trimmed;
        rebuildVisible(m_query.isEmpty());
    }

    const QStringList& selectedIds() const noexcept
    {
        return m_selected;
    }

    QString labelForId(const QString& id) const
    {
        for (const ListItem& item : m_items)
        {
            if (item.m_id == id)
            {
                return item.m_label;
            }
        }
        return id;
    }

    bool isExactTopMatch(const QString& query) const
    {
        const QString trimmed = query.trimmed();
        if (trimmed.isEmpty() || m_visible.isEmpty())
        {
            return false;
        }
        const ListItem& top = m_items.at(m_visible.first());
        return top.m_label.compare(trimmed, Qt::CaseInsensitive) == 0 ||
               top.m_id.compare(trimmed, Qt::CaseInsensitive) == 0;
    }

    void toggleRow(int row)
    {
        if (row < 0 || row >= m_visible.size())
        {
            return;
        }
        const QModelIndex idx = index(row, 0);
        const auto current =
            static_cast<Qt::CheckState>(data(idx, Qt::CheckStateRole).toInt());
        setData(idx, current == Qt::Checked ? Qt::Unchecked : Qt::Checked,
                Qt::CheckStateRole);
    }

Q_SIGNALS:
    void selectionChanged();

private:
    void rebuildVisible(bool pinselected)
    {
        beginResetModel();
        m_visible.clear();
        m_visible.reserve(m_items.size());

        if (m_query.isEmpty())
        {
            if (pinselected && !m_selected.isEmpty())
            {
                for (int i = 0; i < m_items.size(); ++i)
                {
                    if (m_selected.contains(m_items.at(i).m_id))
                    {
                        m_visible.append(i);
                    }
                }
                for (int i = 0; i < m_items.size(); ++i)
                {
                    if (!m_selected.contains(m_items.at(i).m_id))
                    {
                        m_visible.append(i);
                    }
                }
            }
            else
            {
                for (int i = 0; i < m_items.size(); ++i)
                {
                    m_visible.append(i);
                }
            }
        }
        else
        {
            const QStringList tokens =
                m_query.split(u' ', Qt::SkipEmptyParts);
            QList<RankedItem> matches;
            matches.reserve(m_items.size());
            for (int i = 0; i < m_items.size(); ++i)
            {
                const int rank =
                    matchFilterRank(m_items.at(i), tokens, m_query);
                if (rank >= 0)
                {
                    matches.append(RankedItem{rank, i});
                }
            }
            std::sort(matches.begin(), matches.end(), compareRankedItem);
            for (const RankedItem& match : matches)
            {
                m_visible.append(match.m_source_index);
            }
        }

        endResetModel();
    }

    QList<ListItem> m_items;
    QStringList m_selected;
    QList<int> m_visible;
    QString m_query;
    bool m_multi_select = true;
};

class CheckListDelegate : public QStyledItemDelegate
{
public:
    explicit CheckListDelegate(QObject* parent = nullptr)
        : QStyledItemDelegate(parent)
    {
    }

    QSize sizeHint(const QStyleOptionViewItem& option,
                   const QModelIndex& index) const override
    {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        const QStyle* style =
            option.widget ? option.widget->style() : QApplication::style();
        const int indicator_h = style ? style->pixelMetric(
                                            QStyle::PM_IndicatorHeight, &option,
                                            option.widget)
                                      : 16;
        size.setHeight(qMax(option.fontMetrics.height(), indicator_h) + 6);
        return size;
    }

    bool editorEvent(QEvent* event, QAbstractItemModel* model,
                     const QStyleOptionViewItem& option,
                     const QModelIndex& index) override
    {
        const Qt::ItemFlags item_flags = model->flags(index);
        if (!item_flags.testFlag(Qt::ItemIsUserCheckable) ||
            !item_flags.testFlag(Qt::ItemIsEnabled) ||
            !option.state.testFlag(QStyle::State_Enabled))
        {
            return false;
        }

        const QVariant value = index.data(Qt::CheckStateRole);
        if (!value.isValid())
        {
            return false;
        }

        if (event->type() == QEvent::MouseButtonPress)
        {
            return false;
        }
        if (event->type() == QEvent::MouseButtonDblClick)
        {
            const auto* mouse_event = static_cast<QMouseEvent*>(event);
            return mouse_event->button() == Qt::LeftButton &&
                   option.rect.contains(mouse_event->position().toPoint());
        }
        if (event->type() == QEvent::MouseButtonRelease)
        {
            const auto* mouse_event = static_cast<QMouseEvent*>(event);
            if (mouse_event->button() != Qt::LeftButton ||
                !option.rect.contains(mouse_event->position().toPoint()))
            {
                return false;
            }
        }
        else if (event->type() == QEvent::KeyPress)
        {
            const int key = static_cast<QKeyEvent*>(event)->key();
            if (key != Qt::Key_Space && key != Qt::Key_Select &&
                key != Qt::Key_Return && key != Qt::Key_Enter)
            {
                return false;
            }
        }
        else
        {
            return false;
        }

        const auto state = static_cast<Qt::CheckState>(value.toInt());
        return model->setData(
            index, state == Qt::Checked ? Qt::Unchecked : Qt::Checked,
            Qt::CheckStateRole);
    }
};

}  // namespace ModFilterDetail

namespace
{

QString formatModCategoryLabel(const QString& rawname)
{
    QString label = rawname;
    label.replace(u'-', u' ');
    bool cap_next = true;
    for (QChar& ch : label)
    {
        if (ch.isSpace() || ch == u'/' || ch == u'(')
        {
            cap_next = true;
        }
        else if (cap_next)
        {
            ch = ch.toUpper();
            cap_next = false;
        }
    }
    return label;
}

QLabel* createModFilterSectionLabel(const QString& text, QWidget* parent)
{
    auto* label = new QLabel(text, parent);
    QFont font = label->font();
    font.setWeight(QFont::DemiBold);
    label->setFont(font);
    return label;
}

QLabel* createModFilterMutedLabel(QWidget* parent)
{
    auto* label = new QLabel(parent);
    label->setForegroundRole(QPalette::PlaceholderText);
    return label;
}

QToolButton* createModFilterLinkButton(const QString& text, QWidget* parent)
{
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::TabFocus);
    return button;
}

QStringList versionsToStrings(const std::list<Version>& versions)
{
    QStringList out;
    out.reserve(static_cast<qsizetype>(versions.size()));
    for (const Version& version : versions)
    {
        out.append(version.toString());
    }
    return out;
}

}  // namespace

ModFilterDialog::Filter ModFilterDialog::defaultFilterForInstance(
    MinecraftInstance* instance, ModAPI::ResourceType type, const ModAPI* api)
{
    Filter defaults;
    if (instance == nullptr)
    {
        return defaults;
    }

    auto profile = instance->getPackProfile();
    if (!profile)
    {
        return defaults;
    }

    const QString mc_version = profile->getComponentVersion(u"net.minecraft"_s);
    if (!mc_version.isEmpty())
    {
        defaults.versions.emplace_back(mc_version);
    }

    if (type == ModAPI::Mod && api != nullptr)
    {
        const auto instance_loaders = profile->getModLoaders();
        for (const auto loader : ModAPI::allModLoaders())
        {
            if (instance_loaders.testFlag(loader) &&
                api->supportsModLoader(loader))
            {
                defaults.loaders |= loader;
            }
        }
    }

    return defaults;
}

int ModFilterDialog::activeCustomizationCount(const Filter& filter,
                                              const Filter& defaults)
{
    int count = 0;
    if (filter.versions != defaults.versions)
    {
        ++count;
    }
    if (filter.loaders != defaults.loaders)
    {
        ++count;
    }
    if (filter.side != defaults.side)
    {
        ++count;
    }
    if (filter.releases != defaults.releases)
    {
        ++count;
    }
    count += static_cast<int>(filter.category_ids.size());
    if (filter.hide_installed != defaults.hide_installed)
    {
        ++count;
    }
    if (filter.open_source != defaults.open_source)
    {
        ++count;
    }
    return count;
}

QString ModFilterDialog::formatSummary(
    const Filter& filter, const QList<ModPlatform::Category>& categories)
{
    QStringList lines;

    if (filter.versions.empty())
    {
        lines.append(tr("Versions: All"));
    }
    else
    {
        lines.append(
            tr("Versions: %1").arg(versionsToStrings(filter.versions).join(u", "_s)));
    }

    if (filter.loaders != ModPlatform::Unspecified)
    {
        QStringList loader_names;
        for (const auto loader : ModAPI::allModLoaders())
        {
            if (filter.loaders.testFlag(loader))
            {
                loader_names.append(ModAPI::getModLoaderDisplayName(loader));
            }
        }
        if (!loader_names.isEmpty())
        {
            lines.append(tr("Loaders: %1").arg(loader_names.join(u", "_s)));
        }
    }

    if (!filter.category_ids.isEmpty())
    {
        QStringList cat_names;
        cat_names.reserve(filter.category_ids.size());
        for (const QString& id : filter.category_ids)
        {
            QString found = id;
            for (const auto& category : categories)
            {
                if (category.id == id)
                {
                    found = formatModCategoryLabel(category.name);
                    break;
                }
            }
            cat_names.append(found);
        }
        lines.append(tr("Categories: %1").arg(cat_names.join(u", "_s)));
    }

    if (filter.releases)
    {
        QStringList release_names;
        if (filter.releases.testFlag(ModPlatform::ReleaseType::Release))
        {
            release_names.append(tr("Release"));
        }
        if (filter.releases.testFlag(ModPlatform::ReleaseType::Beta))
        {
            release_names.append(tr("Beta"));
        }
        if (filter.releases.testFlag(ModPlatform::ReleaseType::Alpha))
        {
            release_names.append(tr("Alpha"));
        }
        if (filter.releases.testFlag(ModPlatform::ReleaseType::Unknown))
        {
            release_names.append(tr("Unknown"));
        }
        lines.append(tr("Release type: %1").arg(release_names.join(u", "_s)));
    }

    if (filter.side != ModPlatform::Side::NoSide)
    {
        QString side_text;
        switch (filter.side)
        {
            case ModPlatform::Side::ClientSide:
                side_text = tr("Client");
                break;
            case ModPlatform::Side::ServerSide:
                side_text = tr("Server");
                break;
            case ModPlatform::Side::UniversalSide:
                side_text = tr("Client & Server");
                break;
            case ModPlatform::Side::NoSide:
                break;
        }
        if (!side_text.isEmpty())
        {
            lines.append(tr("Environment: %1").arg(side_text));
        }
    }

    if (filter.hide_installed)
    {
        lines.append(tr("Hide installed items"));
    }
    if (filter.open_source)
    {
        lines.append(tr("Open source only"));
    }

    return lines.join(u'\n');
}

ModFilterDialog::ModFilterDialog(
    const Filter& current, const Filter& defaults, MinecraftInstance* instance,
    ModAPI::ResourceType type, const ModAPI* api,
    const QList<ModPlatform::Category>& categories, bool categoriesloading,
    const Meta::VersionListPtr& versionlist, QWidget* parent)
    : QDialog(parent),
      m_filter(current),
      m_defaults(defaults),
      m_instance(instance),
      m_api(api),
      m_version_list(versionlist),
      m_categories(categories),
      m_type(type),
      m_extended(api != nullptr && api->supportsExtendedFilters()),
      m_categories_loading(categoriesloading)
{
    setObjectName(u"ModFilterDialog"_s);
    setWindowTitle(tr("Filter Options"));
    setWindowModality(Qt::WindowModal);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(8);

    // Section A: Compact flag grid (no stacked QGroupBox chrome)
    auto* options_grid = new QGridLayout();
    options_grid->setContentsMargins(0, 0, 0, 0);
    options_grid->setHorizontalSpacing(12);
    options_grid->setVerticalSpacing(2);
    options_grid->setColumnStretch(1, 1);

    int grid_row = 0;

    if (m_type == ModAPI::Mod && m_api != nullptr)
    {
        options_grid->addWidget(createModFilterSectionLabel(tr("Loaders"), this),
                                grid_row, 0, Qt::AlignLeft | Qt::AlignVCenter);

        auto* primary_row = new QHBoxLayout();
        primary_row->setContentsMargins(0, 0, 0, 0);
        primary_row->setSpacing(12);

        m_extra_loaders_widget = new QWidget(this);
        auto* extra_grid = new QGridLayout(m_extra_loaders_widget);
        extra_grid->setContentsMargins(0, 0, 0, 0);
        extra_grid->setHorizontalSpacing(12);
        extra_grid->setVerticalSpacing(2);

        int extra_count = 0;
        bool has_checked_extra = false;
        for (const auto loader : ModAPI::allModLoaders())
        {
            if (!m_api->supportsModLoader(loader))
            {
                continue;
            }
            const bool is_primary = ModAPI::isPrimaryModLoader(loader);
            auto* checkbox = new QCheckBox(
                ModAPI::getModLoaderDisplayName(loader),
                is_primary ? static_cast<QWidget*>(this)
                           : m_extra_loaders_widget);
            const bool checked = m_filter.loaders.testFlag(loader);
            checkbox->setChecked(checked);
            m_loader_checks.insert(checkbox, loader);
            connect(checkbox, &QCheckBox::toggled, this,
                    &ModFilterDialog::onLoaderToggled);

            if (is_primary)
            {
                primary_row->addWidget(checkbox);
            }
            else
            {
                extra_grid->addWidget(checkbox, extra_count / 5,
                                      extra_count % 5);
                ++extra_count;
                if (checked)
                {
                    has_checked_extra = true;
                }
            }
        }

        if (extra_count > 0)
        {
            m_show_more_loaders = has_checked_extra;
            m_more_loaders_button = createModFilterLinkButton(
                m_show_more_loaders ? tr("Fewer") : tr("More..."), this);
            connect(m_more_loaders_button, &QToolButton::clicked, this,
                    &ModFilterDialog::onToggleMoreLoaders);
            primary_row->addWidget(m_more_loaders_button);
            extra_grid->setColumnStretch(5, 1);
            m_extra_loaders_widget->setVisible(m_show_more_loaders);
        }
        else
        {
            m_extra_loaders_widget->hide();
        }

        primary_row->addStretch(1);
        options_grid->addLayout(primary_row, grid_row, 1);
        ++grid_row;

        if (extra_count > 0)
        {
            options_grid->addWidget(m_extra_loaders_widget, grid_row, 1);
            ++grid_row;
        }
    }

    // Release type row
    {
        options_grid->addWidget(
            createModFilterSectionLabel(tr("Release type"), this), grid_row, 0,
            Qt::AlignLeft | Qt::AlignVCenter);
        auto* release_row = new QHBoxLayout();
        release_row->setContentsMargins(0, 0, 0, 0);
        release_row->setSpacing(12);

        m_release_cb = new QCheckBox(tr("Release"), this);
        m_beta_cb = new QCheckBox(tr("Beta"), this);
        m_alpha_cb = new QCheckBox(tr("Alpha"), this);
        m_unknown_cb = new QCheckBox(tr("Unknown"), this);

        release_row->addWidget(m_release_cb);
        release_row->addWidget(m_beta_cb);
        release_row->addWidget(m_alpha_cb);
        release_row->addWidget(m_unknown_cb);
        release_row->addStretch(1);

        connect(m_release_cb, &QCheckBox::toggled, this,
                &ModFilterDialog::onReleaseToggled);
        connect(m_beta_cb, &QCheckBox::toggled, this,
                &ModFilterDialog::onReleaseToggled);
        connect(m_alpha_cb, &QCheckBox::toggled, this,
                &ModFilterDialog::onReleaseToggled);
        connect(m_unknown_cb, &QCheckBox::toggled, this,
                &ModFilterDialog::onReleaseToggled);

        options_grid->addLayout(release_row, grid_row, 1);
        ++grid_row;
    }

    // Environment row (Modrinth / extended filters)
    if (m_extended)
    {
        options_grid->addWidget(
            createModFilterSectionLabel(tr("Environment"), this), grid_row, 0,
            Qt::AlignLeft | Qt::AlignVCenter);
        auto* side_row = new QHBoxLayout();
        side_row->setContentsMargins(0, 0, 0, 0);
        side_row->setSpacing(12);

        m_client_cb = new QCheckBox(tr("Client"), this);
        m_server_cb = new QCheckBox(tr("Server"), this);
        side_row->addWidget(m_client_cb);
        side_row->addWidget(m_server_cb);
        side_row->addStretch(1);

        connect(m_client_cb, &QCheckBox::toggled, this,
                &ModFilterDialog::onSideToggled);
        connect(m_server_cb, &QCheckBox::toggled, this,
                &ModFilterDialog::onSideToggled);

        options_grid->addLayout(side_row, grid_row, 1);
        ++grid_row;
    }

    // Options row
    {
        options_grid->addWidget(createModFilterSectionLabel(tr("Options"), this),
                                grid_row, 0, Qt::AlignLeft | Qt::AlignVCenter);
        auto* misc_row = new QHBoxLayout();
        misc_row->setContentsMargins(0, 0, 0, 0);
        misc_row->setSpacing(12);

        m_hide_installed_cb = new QCheckBox(tr("Hide installed"), this);
        misc_row->addWidget(m_hide_installed_cb);
        connect(m_hide_installed_cb, &QCheckBox::toggled, this,
                &ModFilterDialog::onHideInstalledToggled);

        if (m_extended)
        {
            m_open_source_cb = new QCheckBox(tr("Open source only"), this);
            misc_row->addWidget(m_open_source_cb);
            connect(m_open_source_cb, &QCheckBox::toggled, this,
                    &ModFilterDialog::onOpenSourceToggled);
        }

        misc_row->addStretch(1);
        options_grid->addLayout(misc_row, grid_row, 1);
        ++grid_row;
    }

    root->addLayout(options_grid);

    auto* divider = new QFrame(this);
    divider->setFrameShape(QFrame::HLine);
    divider->setFrameShadow(QFrame::Sunken);
    root->addWidget(divider);

    // Section B: Side-by-side searchable lists (Minecraft versions & Categories)
    auto* lists_row = new QHBoxLayout();
    lists_row->setContentsMargins(0, 0, 0, 0);
    lists_row->setSpacing(12);

    // Versions column
    {
        auto* versions_col = new QVBoxLayout();
        versions_col->setContentsMargins(0, 0, 0, 0);
        versions_col->setSpacing(6);

        auto* header_row = new QHBoxLayout();
        header_row->setContentsMargins(0, 0, 0, 0);
        header_row->setSpacing(6);
        header_row->addWidget(
            createModFilterSectionLabel(tr("Minecraft versions"), this), 0,
            Qt::AlignVCenter);
        m_versions_status = createModFilterMutedLabel(this);
        header_row->addWidget(m_versions_status, 0, Qt::AlignVCenter);
        header_row->addStretch(1);
        m_versions_clear = createModFilterLinkButton(tr("Clear"), this);
        connect(m_versions_clear, &QToolButton::clicked, this,
                &ModFilterDialog::onClearVersions);
        header_row->addWidget(m_versions_clear, 0, Qt::AlignVCenter);
        versions_col->addLayout(header_row);

        m_versions_search = new QLineEdit(this);
        m_versions_search->setPlaceholderText(tr("Filter versions..."));
        m_versions_search->setClearButtonEnabled(true);
        m_versions_search->installEventFilter(this);
        connect(m_versions_search, &QLineEdit::textChanged, this,
                &ModFilterDialog::onVersionsFilterEdited);
        versions_col->addWidget(m_versions_search);

        m_versions_model =
            new ModFilterDetail::CheckListModel(m_extended, this);
        connect(m_versions_model,
                &ModFilterDetail::CheckListModel::selectionChanged, this,
                &ModFilterDialog::onVersionsSelectionChanged);

        m_versions_view = new QListView(this);
        m_versions_view->setModel(m_versions_model);
        m_versions_view->setItemDelegate(
            new ModFilterDetail::CheckListDelegate(m_versions_view));
        m_versions_view->setUniformItemSizes(true);
        m_versions_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_versions_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_versions_view->setSelectionMode(QAbstractItemView::SingleSelection);
        m_versions_view->setMinimumHeight(140);
        versions_col->addWidget(m_versions_view, 1);

        m_show_all_versions =
            new QCheckBox(tr("Show snapshots and old versions"), this);
        connect(m_show_all_versions, &QCheckBox::toggled, this,
                &ModFilterDialog::onShowAllVersionsToggled);
        versions_col->addWidget(m_show_all_versions);

        lists_row->addLayout(versions_col, 1);
    }

    // Categories column
    {
        m_categories_pane = new QWidget(this);
        auto* categories_col = new QVBoxLayout(m_categories_pane);
        categories_col->setContentsMargins(0, 0, 0, 0);
        categories_col->setSpacing(6);

        auto* header_row = new QHBoxLayout();
        header_row->setContentsMargins(0, 0, 0, 0);
        header_row->setSpacing(6);
        header_row->addWidget(
            createModFilterSectionLabel(tr("Categories"), m_categories_pane), 0,
            Qt::AlignVCenter);
        m_categories_status = createModFilterMutedLabel(m_categories_pane);
        header_row->addWidget(m_categories_status, 0, Qt::AlignVCenter);
        header_row->addStretch(1);
        m_categories_clear =
            createModFilterLinkButton(tr("Clear"), m_categories_pane);
        connect(m_categories_clear, &QToolButton::clicked, this,
                &ModFilterDialog::onClearCategories);
        header_row->addWidget(m_categories_clear, 0, Qt::AlignVCenter);
        categories_col->addLayout(header_row);

        m_categories_search = new QLineEdit(m_categories_pane);
        m_categories_search->setPlaceholderText(tr("Filter categories..."));
        m_categories_search->setClearButtonEnabled(true);
        m_categories_search->installEventFilter(this);
        connect(m_categories_search, &QLineEdit::textChanged, this,
                &ModFilterDialog::onCategoriesFilterEdited);
        categories_col->addWidget(m_categories_search);

        m_categories_model = new ModFilterDetail::CheckListModel(true, this);
        connect(m_categories_model,
                &ModFilterDetail::CheckListModel::selectionChanged, this,
                &ModFilterDialog::onCategoriesSelectionChanged);

        m_categories_view = new QListView(m_categories_pane);
        m_categories_view->setModel(m_categories_model);
        m_categories_view->setItemDelegate(
            new ModFilterDetail::CheckListDelegate(m_categories_view));
        m_categories_view->setUniformItemSizes(true);
        m_categories_view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        m_categories_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_categories_view->setSelectionMode(QAbstractItemView::SingleSelection);
        m_categories_view->setMinimumHeight(140);
        categories_col->addWidget(m_categories_view, 1);

        m_categories_footer = createModFilterMutedLabel(m_categories_pane);
        m_categories_footer->setMinimumHeight(
            m_show_all_versions->sizeHint().height());
        m_categories_footer->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        categories_col->addWidget(m_categories_footer);

        lists_row->addWidget(m_categories_pane, 1);
    }

    root->addLayout(lists_row, 1);

    // Section C: Standard dialog button box
    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::RestoreDefaults | QDialogButtonBox::Ok |
            QDialogButtonBox::Cancel,
        this);
    if (auto* reset_btn = buttons->button(QDialogButtonBox::RestoreDefaults))
    {
        reset_btn->setText(tr("Reset to Defaults"));
        reset_btn->setAutoDefault(false);
        connect(reset_btn, &QPushButton::clicked, this,
                &ModFilterDialog::onResetDefaults);
    }
    if (auto* ok_btn = buttons->button(QDialogButtonBox::Ok))
    {
        ok_btn->setText(tr("Apply"));
        ok_btn->setDefault(false);
        ok_btn->setAutoDefault(false);
    }
    if (auto* cancel_btn = buttons->button(QDialogButtonBox::Cancel))
    {
        cancel_btn->setAutoDefault(false);
    }
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(buttons);

    // Allow Ctrl+Return / Ctrl+Enter to apply from anywhere in the dialog
    auto* apply_return =
        new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), this);
    connect(apply_return, &QShortcut::activated, this, &QDialog::accept);
    auto* apply_enter =
        new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Enter), this);
    connect(apply_enter, &QShortcut::activated, this, &QDialog::accept);

    // Connect asynchronous Minecraft version list if still loading
    if (m_version_list && !m_version_list->isLoaded())
    {
        if (auto* task = m_version_list->getLoadTask())
        {
            connect(task, &Task::succeeded, this,
                    &ModFilterDialog::onVersionIndexLoaded);
            connect(task, &Task::failed, this,
                    &ModFilterDialog::onVersionIndexFailed);
            if (!task->isRunning())
            {
                task->start();
            }
        }
        else
        {
            onVersionIndexFailed();
        }
    }

    syncControlsFromFilter(true);
    populateVersions(true);
    populateCategories(true);

    const bool show_categories =
        m_categories_loading || !m_categories.isEmpty();
    m_categories_pane->setVisible(show_categories);

    // Let the layout enforce the true non-overlapping minimum size rather than
    // hardcoding a smaller setMinimumSize that clips/overlaps children.
    root->activate();
    const QSize hint = sizeHint();
    const QSize min_hint = minimumSizeHint();
    const int target_w = qMax(show_categories ? 660 : 420,
                              qMax(hint.width(), min_hint.width()));
    const int target_h = qMax(500, qMax(hint.height(), min_hint.height()));
    resize(target_w, target_h);
}

void ModFilterDialog::setCategories(
    const QList<ModPlatform::Category>& categories)
{
    m_categories_loading = false;
    m_categories = categories;
    populateCategories(true);
    const bool show_categories = !m_categories.isEmpty();
    m_categories_pane->setVisible(show_categories);
    if (layout() != nullptr)
    {
        layout()->activate();
    }
    const QSize min_size = minimumSizeHint();
    if (width() < min_size.width() || height() < min_size.height())
    {
        resize(qMax(width(), min_size.width()),
               qMax(height(), min_size.height()));
    }
}

bool ModFilterDialog::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_versions_search)
    {
        if (handleSearchLineKey(m_versions_search, m_versions_view,
                                m_versions_model, event))
        {
            return true;
        }
    }
    else if (watched == m_categories_search)
    {
        if (handleSearchLineKey(m_categories_search, m_categories_view,
                                m_categories_model, event))
        {
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
}

bool ModFilterDialog::handleSearchLineKey(
    QLineEdit* edit, QListView* view, ModFilterDetail::CheckListModel* model,
    QEvent* event)
{
    if (event->type() != QEvent::KeyPress)
    {
        return false;
    }
    const auto* key_event = static_cast<QKeyEvent*>(event);
    const int key = key_event->key();
    if (key == Qt::Key_Down)
    {
        if (model->rowCount() > 0)
        {
            view->setFocus(Qt::OtherFocusReason);
            const QModelIndex first = model->index(0, 0);
            view->setCurrentIndex(first);
            return true;
        }
    }
    else if (key == Qt::Key_Return || key == Qt::Key_Enter)
    {
        if (model->rowCount() == 1 || model->isExactTopMatch(edit->text()))
        {
            model->toggleRow(0);
            edit->selectAll();
        }
        else if (model->rowCount() > 0)
        {
            view->setFocus(Qt::OtherFocusReason);
            view->setCurrentIndex(model->index(0, 0));
        }
        return true;
    }
    return false;
}

void ModFilterDialog::populateVersions(bool pinselected)
{
    QList<ModFilterDetail::ListItem> items;
    const QStringList selected = versionsToStrings(m_filter.versions);

    if (m_version_list && m_version_list->isLoaded())
    {
        // Auto-enable snapshots checkbox if current selection contains a
        // non-release version so it is never hidden.
        bool has_selected_non_release = false;
        const int total = m_version_list->rowCount(QModelIndex());
        if (!m_show_all_versions->isChecked() && !selected.isEmpty())
        {
            for (int row = 0; row < total; ++row)
            {
                const QModelIndex idx = m_version_list->index(row, 0);
                const QString id =
                    m_version_list->data(idx, BaseVersionList::VersionIdRole)
                        .toString();
                if (selected.contains(id))
                {
                    const QString type =
                        m_version_list->data(idx, BaseVersionList::TypeRole)
                            .toString();
                    if (type != "release"_L1)
                    {
                        has_selected_non_release = true;
                        break;
                    }
                }
            }
            if (has_selected_non_release)
            {
                const QSignalBlocker block(m_show_all_versions);
                m_show_all_versions->setChecked(true);
            }
        }

        const bool include_all = m_show_all_versions->isChecked();
        items.reserve(total);
        for (int row = 0; row < total; ++row)
        {
            const QModelIndex idx = m_version_list->index(row, 0);
            const QString type =
                m_version_list->data(idx, BaseVersionList::TypeRole).toString();
            if (!include_all && type != "release"_L1)
            {
                continue;
            }
            const QString id =
                m_version_list->data(idx, BaseVersionList::VersionIdRole)
                    .toString();
            if (!id.isEmpty())
            {
                items.append(ModFilterDetail::ListItem{id, id});
            }
        }
    }
    else
    {
        // Show currently selected versions immediately while metadata loads
        for (const QString& id : selected)
        {
            items.append(ModFilterDetail::ListItem{id, id});
        }
    }

    const QSignalBlocker block(m_versions_model);
    m_versions_model->setSelected(selected, false);
    m_versions_model->setItems(std::move(items), pinselected);
    updateVersionsHeader();
}

void ModFilterDialog::populateCategories(bool pinselected)
{
    QList<ModFilterDetail::ListItem> items;
    items.reserve(m_categories.size());
    for (const auto& category : m_categories)
    {
        items.append(ModFilterDetail::ListItem{
            category.id, formatModCategoryLabel(category.name)});
    }

    const QSignalBlocker block(m_categories_model);
    m_categories_model->setSelected(m_filter.category_ids, false);
    m_categories_model->setItems(std::move(items), pinselected);

    const bool ready = !m_categories_loading;
    m_categories_search->setEnabled(ready);
    m_categories_view->setEnabled(ready);
    updateCategoriesHeader();
}

void ModFilterDialog::syncControlsFromFilter(bool pinlists)
{
    for (auto it = m_loader_checks.cbegin(); it != m_loader_checks.cend(); ++it)
    {
        const QSignalBlocker block(it.key());
        it.key()->setChecked(m_filter.loaders.testFlag(it.value()));
    }

    if (m_release_cb != nullptr)
    {
        const QSignalBlocker r_block(m_release_cb);
        const QSignalBlocker b_block(m_beta_cb);
        const QSignalBlocker a_block(m_alpha_cb);
        const QSignalBlocker u_block(m_unknown_cb);
        m_release_cb->setChecked(
            m_filter.releases.testFlag(ModPlatform::ReleaseType::Release));
        m_beta_cb->setChecked(
            m_filter.releases.testFlag(ModPlatform::ReleaseType::Beta));
        m_alpha_cb->setChecked(
            m_filter.releases.testFlag(ModPlatform::ReleaseType::Alpha));
        m_unknown_cb->setChecked(
            m_filter.releases.testFlag(ModPlatform::ReleaseType::Unknown));
    }

    if (m_client_cb != nullptr && m_server_cb != nullptr)
    {
        const QSignalBlocker c_block(m_client_cb);
        const QSignalBlocker s_block(m_server_cb);
        m_client_cb->setChecked(
            m_filter.side == ModPlatform::Side::ClientSide ||
            m_filter.side == ModPlatform::Side::UniversalSide);
        m_server_cb->setChecked(
            m_filter.side == ModPlatform::Side::ServerSide ||
            m_filter.side == ModPlatform::Side::UniversalSide);
    }

    if (m_hide_installed_cb != nullptr)
    {
        const QSignalBlocker block(m_hide_installed_cb);
        m_hide_installed_cb->setChecked(m_filter.hide_installed);
    }
    if (m_open_source_cb != nullptr)
    {
        const QSignalBlocker block(m_open_source_cb);
        m_open_source_cb->setChecked(m_filter.open_source);
    }

    if (m_versions_model != nullptr)
    {
        const QSignalBlocker block(m_versions_model);
        m_versions_model->setSelected(versionsToStrings(m_filter.versions),
                                      pinlists);
        updateVersionsHeader();
    }
    if (m_categories_model != nullptr)
    {
        const QSignalBlocker block(m_categories_model);
        m_categories_model->setSelected(m_filter.category_ids, pinlists);
        updateCategoriesHeader();
    }
}

void ModFilterDialog::updateVersionsHeader()
{
    const QStringList& selected = m_versions_model->selectedIds();
    if (selected.isEmpty())
    {
        m_versions_status->setText(tr("(All)"));
    }
    else if (selected.size() == 1)
    {
        m_versions_status->setText(u"(%1)"_s.arg(selected.first()));
    }
    else
    {
        m_versions_status->setText(tr("(%1 selected)").arg(selected.size()));
    }
    m_versions_clear->setEnabled(!selected.isEmpty());
}

void ModFilterDialog::updateCategoriesHeader()
{
    const QStringList& selected = m_categories_model->selectedIds();
    if (selected.isEmpty())
    {
        m_categories_status->clear();
    }
    else
    {
        m_categories_status->setText(tr("(%1 selected)").arg(selected.size()));
    }
    m_categories_clear->setEnabled(!selected.isEmpty());

    if (m_categories_loading)
    {
        m_categories_footer->setText(tr("Loading categories..."));
    }
    else
    {
        const int shown = m_categories_model->rowCount();
        const int total = m_categories_model->totalCount();
        if (shown != total)
        {
            m_categories_footer->setText(
                tr("Showing %1 of %2").arg(shown).arg(total));
        }
        else
        {
            m_categories_footer->setText(tr("%1 categories").arg(total));
        }
    }
}

void ModFilterDialog::onVersionIndexLoaded()
{
    populateVersions(true);
}

void ModFilterDialog::onVersionIndexFailed()
{
    m_versions_search->setEnabled(false);
    m_versions_view->setEnabled(false);
    m_show_all_versions->setEnabled(false);
}

void ModFilterDialog::onShowAllVersionsToggled(bool /*checked*/)
{
    populateVersions(m_versions_search->text().trimmed().isEmpty());
}

void ModFilterDialog::onVersionsFilterEdited(const QString& text)
{
    m_versions_model->setFilterQuery(text);
}

void ModFilterDialog::onCategoriesFilterEdited(const QString& text)
{
    m_categories_model->setFilterQuery(text);
    updateCategoriesHeader();
}

void ModFilterDialog::onVersionsSelectionChanged()
{
    QStringList selected = m_versions_model->selectedIds();
    selected.sort();

    std::list<Version> updated;
    for (const QString& version : std::as_const(selected))
    {
        updated.emplace_back(version);
    }
    m_filter.versions = std::move(updated);
    updateVersionsHeader();
}

void ModFilterDialog::onCategoriesSelectionChanged()
{
    m_filter.category_ids = m_categories_model->selectedIds();
    updateCategoriesHeader();
}

void ModFilterDialog::onClearVersions()
{
    m_filter.versions.clear();
    const QSignalBlocker block(m_versions_model);
    m_versions_model->setSelected({},
                                  m_versions_search->text().trimmed().isEmpty());
    updateVersionsHeader();
}

void ModFilterDialog::onClearCategories()
{
    m_filter.category_ids.clear();
    const QSignalBlocker block(m_categories_model);
    m_categories_model->setSelected(
        {}, m_categories_search->text().trimmed().isEmpty());
    updateCategoriesHeader();
}

void ModFilterDialog::onLoaderToggled(bool checked)
{
    auto* checkbox = qobject_cast<QCheckBox*>(sender());
    if (checkbox == nullptr)
    {
        return;
    }
    const auto it = m_loader_checks.constFind(checkbox);
    if (it == m_loader_checks.cend())
    {
        return;
    }
    if (checked)
    {
        m_filter.loaders |= it.value();
    }
    else
    {
        m_filter.loaders &= ~it.value();
    }
}

void ModFilterDialog::onToggleMoreLoaders()
{
    m_show_more_loaders = !m_show_more_loaders;
    if (m_extra_loaders_widget != nullptr)
    {
        m_extra_loaders_widget->setVisible(m_show_more_loaders);
    }
    if (m_more_loaders_button != nullptr)
    {
        m_more_loaders_button->setText(m_show_more_loaders ? tr("Fewer")
                                                           : tr("More..."));
    }
    if (layout() != nullptr)
    {
        layout()->activate();
    }
    const QSize min_size = minimumSizeHint();
    if (width() < min_size.width() || height() < min_size.height())
    {
        resize(qMax(width(), min_size.width()),
               qMax(height(), min_size.height()));
    }
}

void ModFilterDialog::onSideToggled(bool /*checked*/)
{
    const bool client = m_client_cb != nullptr && m_client_cb->isChecked();
    const bool server = m_server_cb != nullptr && m_server_cb->isChecked();
    if (client && server)
    {
        m_filter.side = ModPlatform::Side::UniversalSide;
    }
    else if (client)
    {
        m_filter.side = ModPlatform::Side::ClientSide;
    }
    else if (server)
    {
        m_filter.side = ModPlatform::Side::ServerSide;
    }
    else
    {
        m_filter.side = ModPlatform::Side::NoSide;
    }
}

void ModFilterDialog::onReleaseToggled(bool /*checked*/)
{
    ModPlatform::ReleaseTypes releases;
    if (m_release_cb->isChecked())
    {
        releases |= ModPlatform::ReleaseType::Release;
    }
    if (m_beta_cb->isChecked())
    {
        releases |= ModPlatform::ReleaseType::Beta;
    }
    if (m_alpha_cb->isChecked())
    {
        releases |= ModPlatform::ReleaseType::Alpha;
    }
    if (m_unknown_cb->isChecked())
    {
        releases |= ModPlatform::ReleaseType::Unknown;
    }
    m_filter.releases = releases;
}

void ModFilterDialog::onHideInstalledToggled(bool checked)
{
    m_filter.hide_installed = checked;
}

void ModFilterDialog::onOpenSourceToggled(bool checked)
{
    m_filter.open_source = checked;
}

void ModFilterDialog::onResetDefaults()
{
    m_filter = m_defaults;
    m_versions_search->clear();
    m_categories_search->clear();
    syncControlsFromFilter(true);
    populateVersions(true);
}

#include "ModFilterDialog.moc"
#include "moc_ModFilterDialog.cpp"
