#pragma once

#include <QTabWidget>
#include <QButtonGroup>
#include <QString>

#include <list>
#include <memory>

#include "QObjectPtr.h"
#include "Version.h"

#include "meta/Index.h"
#include "meta/VersionList.h"

#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"

class MinecraftInstance;

namespace Ui
{
class ModFilterWidget;
}

class ModFilterWidget : public QTabWidget
{
    Q_OBJECT
public:
    enum VersionButtonID
    {
        Strict = 0,
        Major = 1,
        All = 2,
        Between = 3
    };

    struct Filter
    {
        std::list<Version> versions;

        bool operator==(const Filter& other) const
        {
            return versions == other.versions;
        }
        bool operator!=(const Filter& other) const
        {
            return !(*this == other);
        }
    };

    std::shared_ptr<Filter> m_filter;

public:
    static unique_qobject_ptr<ModFilterWidget> create(
        const Version& version, QWidget* parent = nullptr);
    ~ModFilterWidget();

    void setInstance(MinecraftInstance* instance);

    /// By default all buttons are enabled
    void disableVersionButton(VersionButtonID id, const QString& reason = {});

    std::shared_ptr<Filter> getFilter();
    bool changed() const
    {
        return m_last_version_id != m_version_id;
    }

    Meta::VersionListPtr versionList() const
    {
        return m_version_list;
    }

private:
    ModFilterWidget(const Version& version, QWidget* parent = nullptr);

    inline QString mcVersionStr() const
    {
        return m_instance ? m_instance->getPackProfile()->getComponentVersion(
                                QStringLiteral("net.minecraft"))
                          : QString();
    }
    inline Version mcVersion() const
    {
        return {mcVersionStr()};
    }

    void onVersionIndexLoaded();
    void onVersionIndexFailed();
    void updateMajorVersionButton();
    void populateMajorVersions();

private Q_SLOTS:
    void onVersionFilterChanged(int id);

public:
Q_SIGNALS:
    void filterChanged();
    void filterUnchanged();

private:
    Ui::ModFilterWidget* ui;

    MinecraftInstance* m_instance = nullptr;

    /* Version stuff */
    QButtonGroup m_mcVersion_buttons;

    Meta::VersionListPtr m_version_list;

    /* Used to tell if the filter was changed since the last getFilter() call */
    VersionButtonID m_last_version_id = VersionButtonID::Strict;
    VersionButtonID m_version_id = VersionButtonID::Strict;
    bool m_version_index_failed = false;
};
