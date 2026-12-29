#pragma once

#include <QByteArray>
#include <QIcon>
#include <QList>
#include <QModelIndex>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <memory>

#include "meta/VersionList.h"
#include "minecraft/MinecraftInstance.h"
#include "modplatform/ModAPI.h"
#include "modplatform/ModIndex.h"
#include "net/NetJob.h"
#include "ui/dialogs/ModFilterDialog.h"
#include "ui/pages/BasePage.h"
#include "ui/pages/modplatform/ModModel.h"
#include "ui/widgets/ProgressWidget.h"

class ModDownloadDialog;

namespace Ui
{
class ModPage;
}

/* This page handles most logic related to browsing and selecting mods to
 * download. */
class ModPage : public QWidget, public BasePage
{
    Q_OBJECT

public:
    template <typename T>
    static T* create(ModDownloadDialog* dialog, ModAPI::ResourceType type,
                     MinecraftInstance* instance)
    {
        return new T(dialog, type, instance);
    }

    ~ModPage() override;

    /* Affects what the user sees */
    QWidget* asWidget() override
    {
        return this;
    }
    QString displayName() const override = 0;
    QIcon icon() const override = 0;
    QString id() const override = 0;
    QString helpPage() const override = 0;

    /* Used internally */
    virtual QString metaEntryBase() const = 0;
    virtual QString debugName() const = 0;

    void retranslate() override;
    void focusSearch() override;

    void updateUi();

    virtual bool validateVersion(
        ModPlatform::IndexedVersion& version, QString minecraft,
        ModAPI::ModLoaderTypes loaders = ModAPI::Unspecified) const = 0;
    virtual bool optedOut(ModPlatform::IndexedVersion& /*version*/) const
    {
        return false;
    }

    ModAPI* apiProvider() const
    {
        return api.get();
    }
    const ModFilterDialog::Filter& getFilter() const noexcept
    {
        return m_filter;
    }
    const ModDownloadDialog* getDialog() const
    {
        return dialog;
    }
    ModAPI::ResourceType resourceType() const
    {
        return m_resourceType;
    }

    /** Get the current term in the search bar. */
    QString getSearchTerm() const;
    /** Programatically set the term in the search bar. */
    void setSearchTerm(const QString& term);

    ModPlatform::IndexedPack& getCurrent()
    {
        return current;
    }
    void updateModVersions(int previous = -1);

    void openedImpl() override;
    void closedImpl() override;
    bool eventFilter(QObject* watched, QEvent* event) override;

    MinecraftInstance* m_instance;

protected:
    ModPage(ModDownloadDialog* dialog, ModAPI::ResourceType type,
            MinecraftInstance* instance, ModAPI* api);
    void initializeListModel(ModPlatform::ListModel* model);
    void updateSelectionButton();

protected Q_SLOTS:
    virtual void filterMods();
    void triggerSearch();
    void onSelectionChanged(QModelIndex index, QModelIndex previous);
    void onVersionSelectionChanged(QString text);
    void onModSelected();

private:
    void loadCategories();
    void onCategoriesLoaded();
    void onCategoriesFailed(QString reason);
    void updateFilterButton();
    void updateSearchPlaceholder();
    void applyFilterChange(const ModFilterDialog::Filter& previous);
    void onLogoLoaded(const QString& logo);
    void updateAmbientAccent();

protected:
    Ui::ModPage* ui = nullptr;
    ModDownloadDialog* dialog = nullptr;

    ModFilterDialog::Filter m_filter;
    ModFilterDialog::Filter m_default_filter;
    Meta::VersionListPtr m_version_list;
    QList<ModPlatform::Category> m_categories;
    QPointer<ModFilterDialog> m_active_filter_dialog;

    ProgressWidget m_fetch_progress;

    ModPlatform::ListModel* listModel = nullptr;
    ModPlatform::IndexedPack current;

    std::unique_ptr<ModAPI> api;

    NetJob::Ptr m_categories_job;
    QByteArray m_categories_response;
    bool m_categories_loaded = false;

    ModAPI::ResourceType m_resourceType;
    QString m_typeString;

    int selectedVersion = -1;

    // Used to do instant searching with a delay to cache quick changes
    QTimer m_search_timer;
};
