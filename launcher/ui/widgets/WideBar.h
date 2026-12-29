#pragma once

#include <QAction>
#include <QList>
#include <QString>
#include <QToolBar>

class QMenu;

class WideBar : public QToolBar
{
    Q_OBJECT

public:
    explicit WideBar(const QString& title, QWidget* parent = nullptr);
    explicit WideBar(QWidget* parent = nullptr);
    ~WideBar() override = default;

    void addAction(QAction* action);
    void addSeparator();

    void insertSpacer(QAction* action);
    void insertSeparator(QAction* before);
    void insertActionBefore(QAction* before, QAction* action);
    void insertActionAfter(QAction* after, QAction* action);

    QMenu* createContextMenu(QWidget* parent = nullptr,
                             const QString& title = QString()) const;

private:
    struct BarEntry
    {
        enum Type
        {
            None,
            Action,
            Separator,
            Spacer
        };

        Type m_type = None;
        QAction* m_q_action = nullptr;
        QAction* m_wide_action = nullptr;
    };

    QList<BarEntry>::iterator getMatching(const QAction* action);

private:
    QList<BarEntry> m_entries;
};
