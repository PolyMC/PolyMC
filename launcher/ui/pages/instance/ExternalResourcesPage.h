#pragma once

#include <QIcon>
#include <QMainWindow>
#include <QModelIndex>
#include <QPoint>
#include <QSortFilterProxyModel>
#include <QString>

#include <memory>

#include "minecraft/MinecraftInstance.h"
#include "ui/pages/BasePage.h"

class ResourceFolderModel;

namespace Ui
{
class ExternalResourcesPage;
}

/* This page is used as a base for pages in which the user can manage external
 * resources related to the game, such as mods, shaders or resource packs. */
class ExternalResourcesPage : public QMainWindow, public BasePage
{
    Q_OBJECT

public:
    explicit ExternalResourcesPage(MinecraftInstance* instance,
                                   ResourceFolderModel* model,
                                   QWidget* parent = nullptr);
    virtual ~ExternalResourcesPage();

    virtual QString displayName() const override = 0;
    virtual QIcon icon() const override = 0;
    virtual QString id() const override = 0;
    virtual QString helpPage() const override = 0;

    virtual bool shouldDisplay() const override = 0;

    void openedImpl() override;
    void closedImpl() override;

    void retranslate() override;
    void focusSearch() override;

    void setFilter(const QString& filter)
    {
        m_fileSelectionFilter = filter;
    }

protected:
    bool eventFilter(QObject* object, QEvent* event) override;
    bool listFilter(QKeyEvent* event);
    QMenu* createPopupMenu() override;

    void setupDownloadAction(const QString& text, const QString& tooltip);
    void setAllowAddWhileRunning(bool allow);
    [[nodiscard]] bool canAdd() const noexcept
    {
        return m_controlsEnabled || m_allow_add_while_running;
    }

public Q_SLOTS:
    bool current(const QModelIndex& current, const QModelIndex& previous);

    virtual bool onSelectionChanged(const QModelIndex& current,
                                    const QModelIndex& previous);

protected Q_SLOTS:
    void itemActivated(const QModelIndex& index);
    void filterTextChanged(const QString& contents);
    virtual void runningStateChanged(bool running);

    virtual void addItem();
    virtual void removeItem();

    virtual void enableItem();
    virtual void disableItem();

    virtual void viewFolder();
    virtual void viewConfigs();

    void ShowContextMenu(const QPoint& pos);

protected:
    MinecraftInstance* m_instance = nullptr;

    Ui::ExternalResourcesPage* ui = nullptr;
    ResourceFolderModel* m_model;
    QSortFilterProxyModel* m_filterModel = nullptr;

    QString m_fileSelectionFilter;
    QString m_viewFilter;

    bool m_controlsEnabled = true;
    bool m_hasDownloadAction = false;
    bool m_allow_add_while_running = false;
};
