#include "WideBar.h"
#include <QToolButton>
#include <QMenu>
#include <QWidget>

#include <utility>

class ActionButton : public QToolButton
{
    Q_OBJECT
public:
    ActionButton(QAction* action, QWidget* parent = nullptr)
        : QToolButton(parent), m_action(action)
    {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        setFocusPolicy(Qt::TabFocus);
        connect(action, &QAction::changed, this, &ActionButton::actionChanged);
        connect(this, &ActionButton::clicked, action, &QAction::trigger);
        actionChanged();
    }
private Q_SLOTS:
    void actionChanged()
    {
        if (!m_action->objectName().isEmpty())
        {
            setObjectName(m_action->objectName());
        }
        setEnabled(m_action->isEnabled());
        setCheckable(m_action->isCheckable());
        setChecked(m_action->isChecked());
        setText(m_action->text());
        setIcon(m_action->icon());
        setToolTip(m_action->toolTip());
        setHidden(!m_action->isVisible());
    }

private:
    QAction* m_action;
};

WideBar::WideBar(const QString& title, QWidget* parent)
    : QToolBar(title, parent)
{
    setFloatable(false);
    setMovable(false);
}

WideBar::WideBar(QWidget* parent) : QToolBar(parent)
{
    setFloatable(false);
    setMovable(false);
}

struct WideBar::BarEntry
{
    enum Type
    {
        None,
        Action,
        Separator,
        Spacer
    } type = None;
    QAction* qAction = nullptr;
    QAction* wideAction = nullptr;
};

WideBar::~WideBar()
{
    for (auto* entry : std::as_const(m_entries))
    {
        delete entry;
    }
}

void WideBar::addAction(QAction* action)
{
    auto* entry = new BarEntry();
    entry->qAction = addWidget(new ActionButton(action, this));
    entry->wideAction = action;
    entry->type = BarEntry::Action;
    m_entries.push_back(entry);
}

void WideBar::addSeparator()
{
    auto* entry = new BarEntry();
    entry->qAction = QToolBar::addSeparator();
    entry->type = BarEntry::Separator;
    m_entries.push_back(entry);
}

QList<WideBar::BarEntry*>::iterator WideBar::getMatching(const QAction* action)
{
    auto iter = m_entries.begin();
    while (iter != m_entries.end() && (*iter)->wideAction != action)
    {
        ++iter;
    }
    return iter;
}

void WideBar::insertActionBefore(QAction* before, QAction* action)
{
    const auto iter = getMatching(before);
    if (iter == m_entries.end())
    {
        return;
    }

    auto* entry = new BarEntry();
    entry->qAction =
        insertWidget((*iter)->qAction, new ActionButton(action, this));
    entry->wideAction = action;
    entry->type = BarEntry::Action;
    m_entries.insert(iter, entry);
}

void WideBar::insertActionAfter(QAction* after, QAction* action)
{
    const auto iter = getMatching(after);
    if (iter == m_entries.end())
    {
        return;
    }

    const auto next = iter + 1;
    auto* entry = new BarEntry();
    auto* button = new ActionButton(action, this);
    entry->qAction = next == m_entries.end()
                         ? addWidget(button)
                         : insertWidget((*next)->qAction, button);
    entry->wideAction = action;
    entry->type = BarEntry::Action;
    m_entries.insert(next, entry);
}

void WideBar::insertSpacer(QAction* action)
{
    const auto iter = getMatching(action);
    if (iter == m_entries.end())
    {
        return;
    }

    auto* spacer = new QWidget();
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    auto* entry = new BarEntry();
    entry->qAction = insertWidget((*iter)->qAction, spacer);
    entry->type = BarEntry::Spacer;
    m_entries.insert(iter, entry);
}

void WideBar::insertSeparator(QAction* before)
{
    const auto iter = getMatching(before);
    if (iter == m_entries.end())
    {
        return;
    }

    auto* entry = new BarEntry();
    entry->qAction = QToolBar::insertSeparator((*iter)->qAction);
    entry->type = BarEntry::Separator;
    m_entries.insert(iter, entry);
}

QMenu* WideBar::createContextMenu(QWidget* parent, const QString& title) const
{
    auto* context_menu = new QMenu(title, parent);
    for (const auto* entry : m_entries)
    {
        switch (entry->type)
        {
            default:
            case BarEntry::None:
                break;
            case BarEntry::Separator:
            case BarEntry::Spacer:
                context_menu->addSeparator();
                break;
            case BarEntry::Action:
                context_menu->addAction(entry->wideAction);
                break;
        }
    }
    return context_menu;
}

#include "WideBar.moc"

#include "moc_WideBar.cpp"
