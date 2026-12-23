#include "ModFilterWidget.h"
#include "ui_ModFilterWidget.h"

#include <QAbstractButton>

#include "Application.h"
#include "meta/Version.h"
#include "tasks/Task.h"

unique_qobject_ptr<ModFilterWidget> ModFilterWidget::create(
    const Version& default_version, QWidget* parent)
{
    auto filter_widget = new ModFilterWidget(default_version, parent);

    if (!filter_widget->versionList()->isLoaded())
    {
        auto task = filter_widget->versionList()->getLoadTask();
        if (task)
        {
            // Use the widget as context, the task can outlive it
            connect(task.get(), &Task::succeeded, filter_widget,
                    &ModFilterWidget::onVersionIndexLoaded);
            connect(task.get(), &Task::failed, filter_widget,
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
        auto previous_versions = m_filter->versions;
        populateMajorVersions();
        if (m_filter->versions != previous_versions)
        {
            emit filterChanged();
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
    if (!mcVersionStr().contains('.'))
    {
        ui->majorVersionButton->setText(
            tr("Major version match (unsupported)"));
        disableVersionButton(VersionButtonID::Major);
        return;
    }

    auto mcVersionSplit = mcVersionStr().split(".");
    ui->majorVersionButton->setText(
        tr("Major version match (= %1.%2.x)")
            .arg(mcVersionSplit[0], mcVersionSplit[1]));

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
    m_filter->versions.clear();
    auto versionSplit = mcVersionStr().split(".");
    if (versionSplit.size() < 2)
    {
        return;
    }

    const QString major_version =
        QString("%1.%2").arg(versionSplit[0], versionSplit[1]);
    const QString major_prefix = major_version + QLatin1Char('.');

    if (m_version_list)
    {
        const auto versions = m_version_list->versions();
        for (const auto& ver : versions)
        {
            if (!ver || ver->type() != QLatin1String("release"))
            {
                continue;
            }
            const QString verStr = ver->version();
            if (verStr == major_version || verStr.startsWith(major_prefix))
            {
                m_filter->versions.emplace_back(verStr);
            }
        }
    }

    if (m_filter->versions.empty())
    {
        m_filter->versions.push_front(mcVersion());
    }
}

ModFilterWidget::ModFilterWidget(const Version& def, QWidget* parent)
    : QTabWidget(parent), m_filter(new Filter()), ui(new Ui::ModFilterWidget)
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

    m_filter->versions.push_front(def);

    m_version_list = APPLICATION->metadataIndex()->get("net.minecraft");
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

std::shared_ptr<ModFilterWidget::Filter> ModFilterWidget::getFilter()
{
    m_last_version_id = m_version_id;
    emit filterUnchanged();
    return m_filter;
}

void ModFilterWidget::disableVersionButton(VersionButtonID id, QString reason)
{
    QAbstractButton* btn = nullptr;

    switch (id)
    {
        case (VersionButtonID::Strict):
            btn = ui->strictVersionButton;
            break;
        case (VersionButtonID::Major):
            btn = ui->majorVersionButton;
            break;
        case (VersionButtonID::All):
            btn = ui->allVersionsButton;
            break;
        case (VersionButtonID::Between):
        default:
            break;
    }

    if (btn)
    {
        btn->setEnabled(false);
        if (!reason.isEmpty())
        {
            btn->setText(btn->text() + QString(" (%1)").arg(reason));
        }
    }
}

void ModFilterWidget::onVersionFilterChanged(int id)
{
    // ui->lowerVersionComboBox->setEnabled(id == VersionButtonID::Between);
    // ui->upperVersionComboBox->setEnabled(id == VersionButtonID::Between);

    auto cast_id = (VersionButtonID)id;
    if (cast_id != m_version_id)
    {
        m_version_id = cast_id;
    }
    else
    {
        return;
    }

    m_filter->versions.clear();

    switch (cast_id)
    {
        case (VersionButtonID::Strict):
            m_filter->versions.push_front(mcVersion());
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
        emit filterChanged();
    }
    else
    {
        emit filterUnchanged();
    }
}

ModFilterWidget::~ModFilterWidget()
{
    delete ui;
}

#include "moc_ModFilterWidget.cpp"
