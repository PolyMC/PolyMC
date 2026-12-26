#include "Application.h"
#include "ExternalResourcesPage.h"
#include "ui_ExternalResourcesPage.h"

#include "DesktopServices.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "ui/GuiUtil.h"
#include "ui/widgets/ModListView.h"

#include <QAction>
#include <QEvent>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QWidget>

#include <utility>

using namespace Qt::StringLiterals;

ExternalResourcesPage::ExternalResourcesPage(
    MinecraftInstance* instance, ResourceFolderModel* model,
    QWidget* parent)
    : QMainWindow(parent),
      m_instance(instance),
      ui(new Ui::ExternalResourcesPage),
      m_model(model)
{
    ui->setupUi(this);

    ExternalResourcesPage::runningStateChanged(m_instance->isRunning());

    ui->actionsToolbar->insertSpacer(ui->actionViewConfigs);

    m_filterModel = model->createFilterProxyModel(this);
    m_filterModel->setDynamicSortFilter(true);
    m_filterModel->setFilterCaseSensitivity(Qt::CaseInsensitive);
    m_filterModel->setSortCaseSensitivity(Qt::CaseInsensitive);
    m_filterModel->setSourceModel(m_model);
    m_filterModel->setFilterKeyColumn(-1);
    ui->treeView->setModel(m_filterModel);

    ui->treeView->installEventFilter(this);
    ui->treeView->sortByColumn(1, Qt::AscendingOrder);
    ui->treeView->setContextMenuPolicy(Qt::CustomContextMenu);

    // The default function names by Qt are pretty ugly, so let's just connect
    // the actions manually, to make it easier to read :)
    connect(ui->actionAddItem, &QAction::triggered, this,
            &ExternalResourcesPage::addItem);
    connect(ui->actionRemoveItem, &QAction::triggered, this,
            &ExternalResourcesPage::removeItem);
    connect(ui->actionEnableItem, &QAction::triggered, this,
            &ExternalResourcesPage::enableItem);
    connect(ui->actionDisableItem, &QAction::triggered, this,
            &ExternalResourcesPage::disableItem);
    connect(ui->actionViewConfigs, &QAction::triggered, this,
            &ExternalResourcesPage::viewConfigs);
    connect(ui->actionViewFolder, &QAction::triggered, this,
            &ExternalResourcesPage::viewFolder);

    connect(ui->treeView, &ModListView::customContextMenuRequested, this,
            &ExternalResourcesPage::ShowContextMenu);
    connect(ui->treeView, &ModListView::activated, this,
            &ExternalResourcesPage::itemActivated);

    auto selection_model = ui->treeView->selectionModel();
    connect(selection_model, &QItemSelectionModel::currentChanged, this,
            &ExternalResourcesPage::current);
    connect(ui->filterEdit, &QLineEdit::textChanged, this,
            &ExternalResourcesPage::filterTextChanged);
    connect(m_instance, &MinecraftInstance::runningStatusChanged, this,
            &ExternalResourcesPage::runningStateChanged);
}

ExternalResourcesPage::~ExternalResourcesPage()
{
    delete ui;
}

QMenu* ExternalResourcesPage::createPopupMenu()
{
    QMenu* filtered_menu = QMainWindow::createPopupMenu();
    filtered_menu->removeAction(ui->actionsToolbar->toggleViewAction());
    return filtered_menu;
}

void ExternalResourcesPage::setupDownloadAction(const QString& text,
                                                const QString& tooltip)
{
    m_hasDownloadAction = true;
    ui->actionDownloadItem->setText(text);
    ui->actionDownloadItem->setToolTip(tooltip);
    ui->actionDownloadItem->setEnabled(canAdd());
    ui->actionAddItem->setText(tr("Add file"));
    ui->actionAddItem->setToolTip(tr("Add a locally downloaded file"));

    ui->actionsToolbar->insertActionBefore(ui->actionAddItem,
                                           ui->actionDownloadItem);
}

void ExternalResourcesPage::setAllowAddWhileRunning(bool allow)
{
    m_allow_add_while_running = allow;
    ui->actionAddItem->setEnabled(canAdd());
    if (m_hasDownloadAction)
    {
        ui->actionDownloadItem->setEnabled(canAdd());
    }
}

void ExternalResourcesPage::ShowContextMenu(const QPoint& pos)
{
    QPointer<QMenu> menu =
        ui->actionsToolbar->createContextMenu(this, tr("Context menu"));
    if (menu->actions().contains(ui->actionUpdateItem))
    {
        menu->insertAction(ui->actionUpdateItem, ui->actionDisableUpdates);
    }
    menu->exec(ui->treeView->mapToGlobal(pos));
    delete menu.data();
}

void ExternalResourcesPage::openedImpl()
{
    m_model->startWatching();
}

void ExternalResourcesPage::closedImpl()
{
    m_model->stopWatching();
}

void ExternalResourcesPage::retranslate()
{
    ui->retranslateUi(this);
}

void ExternalResourcesPage::focusSearch()
{
    ui->filterEdit->setFocus();
    ui->filterEdit->selectAll();
}

void ExternalResourcesPage::itemActivated(const QModelIndex&)
{
    if (!m_controlsEnabled)
    {
        return;
    }

    const auto selection = m_filterModel->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_model->setResourceEnabled(selection.indexes(), EnableAction::TOGGLE);
}

void ExternalResourcesPage::filterTextChanged(const QString& contents)
{
    m_viewFilter = contents;
    m_filterModel->setFilterRegularExpression(m_viewFilter);
}

void ExternalResourcesPage::runningStateChanged(bool running)
{
    if (m_controlsEnabled == !running)
    {
        return;
    }

    m_controlsEnabled = !running;
    ui->actionAddItem->setEnabled(canAdd());
    ui->actionDisableItem->setEnabled(m_controlsEnabled);
    ui->actionEnableItem->setEnabled(m_controlsEnabled);
    ui->actionRemoveItem->setEnabled(m_controlsEnabled);
    if (m_hasDownloadAction)
    {
        ui->actionDownloadItem->setEnabled(canAdd());
    }
}

bool ExternalResourcesPage::shouldDisplay() const
{
    return true;
}

bool ExternalResourcesPage::listFilter(QKeyEvent* event)
{
    switch (event->key())
    {
        case Qt::Key_Delete:
            removeItem();
            return true;
        case Qt::Key_Plus:
            addItem();
            return true;
        default:
            break;
    }
    return QWidget::eventFilter(ui->treeView, event);
}

bool ExternalResourcesPage::eventFilter(QObject* object, QEvent* event)
{
    if (event->type() != QEvent::KeyPress)
    {
        return QWidget::eventFilter(object, event);
    }

    if (object == ui->treeView)
    {
        auto* key_event = static_cast<QKeyEvent*>(event);
        return listFilter(key_event);
    }

    return QWidget::eventFilter(object, event);
}

void ExternalResourcesPage::addItem()
{
    if (!canAdd())
    {
        return;
    }

    const auto files = GuiUtil::BrowseForFiles(
        helpPage(),
        tr("Select %1",
           "Select whatever type of files the page contains. Example: 'Loader "
           "Mods'")
            .arg(displayName()),
        m_fileSelectionFilter.arg(displayName()),
        APPLICATION->settings()->get(u"CentralModsDir"_s).toString(),
        this->parentWidget());

    if (!files.isEmpty())
    {
        for (const auto& filename : std::as_const(files))
        {
            m_model->installResource(filename);
        }
    }
}

void ExternalResourcesPage::removeItem()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    const auto selection = m_filterModel->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_model->deleteResources(selection.indexes());
}

void ExternalResourcesPage::enableItem()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    const auto selection = m_filterModel->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_model->setResourceEnabled(selection.indexes(), EnableAction::ENABLE);
}

void ExternalResourcesPage::disableItem()
{
    if (!m_controlsEnabled)
    {
        return;
    }

    const auto selection = m_filterModel->mapSelectionToSource(
        ui->treeView->selectionModel()->selection());
    m_model->setResourceEnabled(selection.indexes(), EnableAction::DISABLE);
}

void ExternalResourcesPage::viewConfigs()
{
    DesktopServices::openPath(m_instance->instanceConfigFolder(), true);
}

void ExternalResourcesPage::viewFolder()
{
    DesktopServices::openPath(m_model->dir().absolutePath(), true);
}

bool ExternalResourcesPage::current(const QModelIndex& current,
                                    const QModelIndex& previous)
{
    if (!current.isValid())
    {
        ui->frame->clear();
        return false;
    }

    return onSelectionChanged(current, previous);
}

bool ExternalResourcesPage::onSelectionChanged(const QModelIndex& current,
                                               const QModelIndex& /*previous*/)
{
    const auto source_current = m_filterModel->mapToSource(current);
    const int row = source_current.row();
    const Resource& resource = m_model->at(row);
    ui->frame->updateWithResource(resource);

    return true;
}

#include "moc_ExternalResourcesPage.cpp"
