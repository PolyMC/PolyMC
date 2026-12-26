#include "ModFilterWidget.h"
#include "ui_ModFilterWidget.h"

#include <QAbstractButton>

#include "Application.h"
#include "meta/Version.h"
#include "tasks/Task.h"

using namespace Qt::StringLiterals;

unique_qobject_ptr<ModFilterWidget> ModFilterWidget::create(
    const Version& version, QWidget* parent)
{
    auto* filter_widget = new ModFilterWidget(version, parent);

    if (!filter_widget->versionList()->isLoaded())
    {
        auto* task = filter_widget->versionList()->getLoadTask();
        if (task)
        {
            // Use the widget as context, the task can outlive it
            connect(task, &Task::succeeded, filter_widget,
                    &ModFilterWidget::onVersionIndexLoaded);
            connect(task, &Task::failed, filter_widget,
                    &ModFilterWidget::onVersionIndexFailed);

            if (!task->isRunning())
            {
                task->start();
            }
        }
        else if (!filter_widget->versionList()->isLoaded())
        {
            filter_widget->onVersionIndexFailed();
        }
    }

    return unique_qobject_ptr<ModFilterWidget>(filter_widget);
}

void ModFilterWidget::onVersionIndexLoaded()
{
    m_version_index_failed = false;
    if (m_instance)
    {
        updateMajorVersionButton();
    }
    if (m_version_id == VersionButtonID::Major)
    {
        const auto previous_versions = m_filter.versions;
        populateMajorVersions();
        if (m_filter.versions != previous_versions)
        {
            Q_EMIT filterChanged();
        }
    }
}

void ModFilterWidget::onVersionIndexFailed()
{
    m_version_index_failed = true;
    if (m_instance)
    {
        updateMajorVersionButton();
    }
    else if (!m_version_list->isLoaded())
    {
        disableVersionButton(VersionButtonID::Major,
                             tr("failed to get version index"));
    }
}

void ModFilterWidget::updateMajorVersionButton()
{
    // we can't do this for snapshots sadly
    const QString version_str = mcVersionStr();
    const qsizetype first_dot = version_str.indexOf(u'.');
    if (first_dot < 0)
    {
        ui->majorVersionButton->setText(
            tr("Major version match (unsupported)"));
        disableVersionButton(VersionButtonID::Major);
        return;
    }

    const QStringView view(version_str);
    const qsizetype second_dot = view.indexOf(u'.', first_dot + 1);
    const QStringView major_part = view.first(first_dot);
    const QStringView minor_part =
        second_dot < 0 ? view.sliced(first_dot + 1)
                       : view.sliced(first_dot + 1, second_dot - first_dot - 1);
    ui->majorVersionButton->setText(
        tr("Major version match (= %1.%2.x)").arg(major_part, minor_part));

    if (m_version_list->isLoaded())
    {
        ui->majorVersionButton->setEnabled(true);
    }
    else if (m_version_index_failed)
    {
        disableVersionButton(VersionButtonID::Major,
                             tr("failed to get version index"));
    }
    else
    {
        disableVersionButton(VersionButtonID::Major, tr("loading..."));
    }
}

void ModFilterWidget::populateMajorVersions()
{
    m_filter.versions.clear();
    const QString version_str = mcVersionStr();
    const qsizetype first_dot = version_str.indexOf(u'.');
    if (first_dot < 0)
    {
        return;
    }

    const QStringView view(version_str);
    const qsizetype second_dot = view.indexOf(u'.', first_dot + 1);
    const QStringView major_view =
        second_dot < 0 ? view : view.first(second_dot);
    const QString major_prefix = major_view + u'.';

    const auto versions = m_version_list->versions();
    for (const auto& version : versions)
    {
        if (version->type() != "release"_L1)
        {
            continue;
        }
        const QString version_string = version->version();
        if (version_string == major_view ||
            version_string.startsWith(major_prefix))
        {
            m_filter.versions.emplace_back(version_string);
        }
    }

    if (m_filter.versions.empty())
    {
        m_filter.versions.push_front(mcVersion());
    }
}

ModFilterWidget::ModFilterWidget(const Version& version, QWidget* parent)
    : QTabWidget(parent), ui(new Ui::ModFilterWidget)
{
    ui->setupUi(this);

    m_mcVersion_buttons.addButton(ui->strictVersionButton,
                                  VersionButtonID::Strict);
    ui->strictVersionButton->click();
    m_mcVersion_buttons.addButton(ui->majorVersionButton,
                                  VersionButtonID::Major);
    m_mcVersion_buttons.addButton(ui->allVersionsButton, VersionButtonID::All);
    // m_mcVersion_buttons.addButton(ui->betweenVersionsButton,
    // VersionButtonID::Between);

    connect(&m_mcVersion_buttons, &QButtonGroup::idClicked, this,
            &ModFilterWidget::onVersionFilterChanged);

    m_filter.versions.push_front(version);

    m_version_list = APPLICATION->metadataIndex()->get(u"net.minecraft"_s);
    setHidden(true);
}

void ModFilterWidget::setInstance(MinecraftInstance* instance)
{
    m_instance = instance;

    ui->strictVersionButton->setText(
        tr("Strict match (= %1)").arg(mcVersionStr()));

    updateMajorVersionButton();
    ui->allVersionsButton->setText(tr("Any version"));
    // ui->betweenVersionsButton->setText(
    //     tr("Between two versions"));
}

const ModFilterWidget::Filter& ModFilterWidget::getFilter()
{
    m_last_version_id = m_version_id;
    Q_EMIT filterUnchanged();
    return m_filter;
}

void ModFilterWidget::disableVersionButton(VersionButtonID id,
                                           const QString& reason)
{
    QAbstractButton* button = nullptr;

    switch (id)
    {
        case (VersionButtonID::Strict):
            button = ui->strictVersionButton;
            break;
        case (VersionButtonID::Major):
            button = ui->majorVersionButton;
            break;
        case (VersionButtonID::All):
            button = ui->allVersionsButton;
            break;
        case (VersionButtonID::Between):
        default:
            break;
    }

    if (button)
    {
        button->setEnabled(false);
        if (!reason.isEmpty())
        {
            button->setText(button->text() + u" (%1)"_s.arg(reason));
        }
    }
}

void ModFilterWidget::onVersionFilterChanged(int id)
{
    // ui->lowerVersionComboBox->setEnabled(id == VersionButtonID::Between);
    // ui->upperVersionComboBox->setEnabled(id == VersionButtonID::Between);

    const auto button_id = static_cast<VersionButtonID>(id);
    if (button_id == m_version_id)
    {
        return;
    }
    m_version_id = button_id;

    m_filter.versions.clear();

    switch (button_id)
    {
        case (VersionButtonID::Strict):
            m_filter.versions.push_front(mcVersion());
            break;
        case (VersionButtonID::Major):
            populateMajorVersions();
            break;
        case (VersionButtonID::All):
            // Empty list to avoid enumerating all versions :P
            break;
        case (VersionButtonID::Between):
            // TODO
            break;
    }

    if (changed())
    {
        Q_EMIT filterChanged();
    }
    else
    {
        Q_EMIT filterUnchanged();
    }
}

ModFilterWidget::~ModFilterWidget()
{
    delete ui;
}

#include "moc_ModFilterWidget.cpp"
