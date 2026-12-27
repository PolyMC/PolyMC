#include "VersionSelectWidget.h"

#include <QProgressBar>
#include <QVBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <limits>

#include "Application.h"
#include "VersionProxyModel.h"
#include "settings/SettingsObject.h"

#include "ui/dialogs/CustomMessageBox.h"

using namespace Qt::StringLiterals;

VersionSelectWidget::VersionSelectWidget(QWidget* parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("VersionSelectWidget"));
    verticalLayout = new QVBoxLayout(this);
    verticalLayout->setObjectName(QStringLiteral("verticalLayout"));
    verticalLayout->setContentsMargins(0, 0, 0, 0);

    m_proxyModel = new VersionProxyModel(this);

    listView = new VersionListView(this);
    listView->setObjectName(QStringLiteral("listView"));
#ifndef QT_NO_ACCESSIBILITY
    listView->setAccessibleName(tr("Versions"));
#endif
    listView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    listView->setAlternatingRowColors(true);
    listView->setRootIsDecorated(false);
    listView->setItemsExpandable(false);
    listView->setWordWrap(true);
    listView->header()->setCascadingSectionResizes(true);
    listView->header()->setStretchLastSection(false);
    listView->setModel(m_proxyModel);
    verticalLayout->addWidget(listView);

    ignoreDuplicates = new QCheckBox(this);
    ignoreDuplicates->setObjectName(QStringLiteral("ignoreDuplicates"));
    ignoreDuplicates->setHidden(true);
    ignoreDuplicates->setChecked(
        APPLICATION->settings()->get(u"IgnoreJavaSymlinks"_s).toBool());
    connect(ignoreDuplicates, &QCheckBox::toggled, this,
            &VersionSelectWidget::updateSymlinkSetting);

    verticalLayout->addWidget(ignoreDuplicates);

    sneakyProgressBar = new QProgressBar(this);
    sneakyProgressBar->setObjectName(QStringLiteral("sneakyProgressBar"));
    sneakyProgressBar->setFormat(QStringLiteral("%p%"));
    verticalLayout->addWidget(sneakyProgressBar);
    sneakyProgressBar->setHidden(true);
    connect(listView->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, &VersionSelectWidget::currentRowChanged);

    retranslate();

    // make checkbox the same height as the progress bar to prevent moving the
    // listview around
    const int reserved_height = qMax(sneakyProgressBar->sizeHint().height(),
                                     ignoreDuplicates->sizeHint().height());
    sneakyProgressBar->setMinimumHeight(reserved_height);
    ignoreDuplicates->setMinimumHeight(reserved_height);
}

void VersionSelectWidget::setCurrentVersion(const QString& version)
{
    m_currentVersion = version;
    m_proxyModel->setCurrentVersion(version);
}

void VersionSelectWidget::setEmptyString(const QString& text)
{
    listView->setEmptyString(text);
}

void VersionSelectWidget::setEmptyErrorString(const QString& text)
{
    listView->setEmptyErrorString(text);
}

void VersionSelectWidget::setEmptyMode(VersionListView::EmptyMode mode)
{
    listView->setEmptyMode(mode);
}

VersionSelectWidget::~VersionSelectWidget()
{
}

void VersionSelectWidget::setResizeOn(int column)
{
    listView->header()->setSectionResizeMode(resizeOnColumn,
                                             QHeaderView::ResizeToContents);
    resizeOnColumn = column;
    listView->header()->setSectionResizeMode(resizeOnColumn,
                                             QHeaderView::Stretch);
}

void VersionSelectWidget::retranslate()
{
    ignoreDuplicates->setText(tr("Don't list duplicate runtimes"));
#ifndef QT_NO_ACCESSIBILITY
    listView->setAccessibleName(tr("Versions"));
#endif
}

void VersionSelectWidget::initialize(BaseVersionList* list, bool java)
{
    m_vlist = list;
    m_isJava = java;
    m_proxyModel->setSourceModel(list);
    listView->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    listView->header()->setSectionResizeMode(resizeOnColumn,
                                             QHeaderView::Stretch);

    ignoreDuplicates->setHidden(!java);

    if (!m_vlist->isLoaded())
    {
        loadList();
    }
    else
    {
        if (m_proxyModel->rowCount() == 0)
        {
            listView->setEmptyMode(VersionListView::String);
        }
        preselect();
    }
}

void VersionSelectWidget::closeEvent(QCloseEvent* event)
{
    QWidget::closeEvent(event);
}

void VersionSelectWidget::loadList()
{
    if (!m_vlist)
    {
        return;
    }

    auto* new_task = m_vlist->getLoadTask();
    if (!new_task)
    {
        return;
    }

    if (loadTask && loadTask != new_task)
    {
        disconnect(loadTask, nullptr, this, nullptr);
    }

    loadTask = new_task;
    connect(loadTask, &Task::succeeded, this,
            &VersionSelectWidget::onTaskSucceeded, Qt::UniqueConnection);
    connect(loadTask, &Task::failed, this, &VersionSelectWidget::onTaskFailed,
            Qt::UniqueConnection);
    connect(loadTask, &Task::progress, this,
            &VersionSelectWidget::changeProgress, Qt::UniqueConnection);

    sneakyProgressBar->setHidden(false);
    ignoreDuplicates->setHidden(true);

    if (!loadTask->isRunning())
    {
        loadTask->start();
    }
}

void VersionSelectWidget::onTaskSucceeded()
{
    if (m_proxyModel->rowCount() == 0)
    {
        listView->setEmptyMode(VersionListView::String);
    }

    sneakyProgressBar->setHidden(true);
    ignoreDuplicates->setHidden(!m_isJava);
    preselect();
    if (loadTask)
    {
        disconnect(loadTask, nullptr, this, nullptr);
        loadTask = nullptr;
    }
}

void VersionSelectWidget::onTaskFailed(const QString& reason)
{
    CustomMessageBox::selectable(this, tr("Error"),
                                 tr("List update failed:\n%1").arg(reason),
                                 QMessageBox::Warning)
        ->show();
    onTaskSucceeded();
}

void VersionSelectWidget::changeProgress(qint64 current, qint64 total)
{
    total = qMax<qint64>(0, total);
    current = qMax<qint64>(0, current);
    while (total > std::numeric_limits<int>::max() ||
           current > std::numeric_limits<int>::max())
    {
        total >>= 1;
        current >>= 1;
    }
    sneakyProgressBar->setMaximum(static_cast<int>(total));
    sneakyProgressBar->setValue(static_cast<int>(current));
}

void VersionSelectWidget::currentRowChanged(const QModelIndex& current,
                                            const QModelIndex&)
{
    const auto variant =
        m_proxyModel->data(current, BaseVersionList::VersionPointerRole);
    Q_EMIT selectedVersionChanged(variant.value<BaseVersionPtr>());
}

void VersionSelectWidget::updateSymlinkSetting()
{
    APPLICATION->settings()->set(u"IgnoreJavaSymlinks"_s,
                                 ignoreDuplicates->isChecked());
    loadList();
}

void VersionSelectWidget::preselect()
{
    if (preselectedAlready)
    {
        return;
    }
    selectCurrent();
    if (preselectedAlready)
    {
        return;
    }
    selectRecommended();
}

void VersionSelectWidget::selectCurrent()
{
    if (m_currentVersion.isEmpty())
    {
        return;
    }
    const auto index = m_proxyModel->getVersion(m_currentVersion);
    if (index.isValid())
    {
        preselectedAlready = true;
        listView->selectionModel()->setCurrentIndex(
            index,
            QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
        listView->scrollTo(index, QAbstractItemView::PositionAtCenter);
    }
}

void VersionSelectWidget::selectRecommended()
{
    const auto index = m_proxyModel->getRecommended();
    if (index.isValid())
    {
        preselectedAlready = true;
        listView->selectionModel()->setCurrentIndex(
            index,
            QItemSelectionModel::SelectCurrent | QItemSelectionModel::Rows);
        listView->scrollTo(index, QAbstractItemView::PositionAtCenter);
    }
}

bool VersionSelectWidget::hasVersions() const
{
    return m_proxyModel->rowCount(QModelIndex()) != 0;
}

BaseVersionPtr VersionSelectWidget::selectedVersion() const
{
    const auto current_index = listView->selectionModel()->currentIndex();
    const auto variant =
        m_proxyModel->data(current_index, BaseVersionList::VersionPointerRole);
    return variant.value<BaseVersionPtr>();
}

void VersionSelectWidget::setExactFilter(BaseVersionList::ModelRoles role,
                                         const QString& filter)
{
    m_proxyModel->setFilter(role, VersionFilter::exact(filter));
}

void VersionSelectWidget::setFuzzyFilter(BaseVersionList::ModelRoles role,
                                         const QString& filter)
{
    m_proxyModel->setFilter(role, VersionFilter::contains(filter));
}

void VersionSelectWidget::setRegexpFilter(BaseVersionList::ModelRoles role,
                                          const QString& filter)
{
    m_proxyModel->setFilter(role, VersionFilter::regexp(filter));
}

#include "moc_VersionSelectWidget.cpp"
