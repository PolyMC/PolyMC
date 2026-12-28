#include "AccessibleInstanceView.h"
#include "InstanceView.h"
#include "Logging.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QAccessible>
#include <QAccessibleWidget>
#include <QHash>
#include <QItemSelectionModel>
#include <QList>
#include <QPersistentModelIndex>
#include <QPoint>
#include <QPointer>
#include <QRect>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QWidget>
#include <utility>

#ifndef QT_NO_ACCESSIBILITY

namespace
{

class AccessibleInstanceViewItem final : public QAccessibleInterface,
                                         public QAccessibleTableCellInterface,
                                         public QAccessibleActionInterface
{
public:
    AccessibleInstanceViewItem(QAbstractItemView* view,
                               const QModelIndex& index)
        : m_view(view), m_index(index)
    {
        if (Q_UNLIKELY(!index.isValid()))
        {
            qCWarning(lcLauncher)
                << "AccessibleInstanceViewItem created with invalid index:"
                << index;
        }
    }

    void* interface_cast(QAccessible::InterfaceType type) override
    {
        if (type == QAccessible::TableCellInterface)
        {
            return static_cast<QAccessibleTableCellInterface*>(this);
        }
        if (type == QAccessible::ActionInterface)
        {
            return static_cast<QAccessibleActionInterface*>(this);
        }
        return nullptr;
    }

    QObject* object() const override
    {
        return nullptr;
    }

    QAccessible::Role role() const override
    {
        return QAccessible::ListItem;
    }

    QAccessible::State state() const override
    {
        QAccessible::State item_state;
        if (!isValid())
        {
            return item_state;
        }

        const QRect item_rect = rect();
        if (item_rect.isEmpty() || !m_view->isVisible())
        {
            item_state.invisible = true;
        }
        else
        {
            QRect viewport_global = m_view->viewport()->rect();
            viewport_global.translate(
                m_view->viewport()->mapToGlobal(QPoint(0, 0)));
            if (!viewport_global.intersects(item_rect))
            {
                item_state.offscreen = true;
            }
        }

        if (const QItemSelectionModel* selection_model =
                m_view->selectionModel())
        {
            if (selection_model->isSelected(m_index))
            {
                item_state.selected = true;
            }
            if (selection_model->currentIndex() == m_index)
            {
                item_state.focused = true;
            }
        }
        if (m_index.model()->data(m_index, Qt::CheckStateRole).toInt() ==
            Qt::Checked)
        {
            item_state.checked = true;
        }

        const Qt::ItemFlags flags = m_index.flags();
        if (!(flags & Qt::ItemIsEnabled))
        {
            item_state.disabled = true;
        }
        if (flags & Qt::ItemIsSelectable)
        {
            item_state.selectable = true;
            item_state.focusable = true;
            if (m_view->selectionMode() == QAbstractItemView::MultiSelection)
            {
                item_state.multiSelectable = true;
            }
            if (m_view->selectionMode() == QAbstractItemView::ExtendedSelection)
            {
                item_state.extSelectable = true;
            }
        }
        return item_state;
    }

    QRect rect() const override
    {
        if (!isValid())
        {
            return {};
        }
        QRect item_rect = m_view->visualRect(m_index);
        if (!item_rect.isNull())
        {
            item_rect.translate(m_view->viewport()->mapTo(m_view, QPoint(0, 0)));
            item_rect.translate(m_view->mapToGlobal(QPoint(0, 0)));
        }
        return item_rect;
    }

    bool isValid() const override
    {
        return m_view && m_view->model() && m_index.isValid();
    }

    QAccessibleInterface* childAt(int, int) const override
    {
        return nullptr;
    }

    int childCount() const override
    {
        return 0;
    }

    int indexOfChild(const QAccessibleInterface*) const override
    {
        return -1;
    }

    QAccessibleInterface* child(int) const override
    {
        return nullptr;
    }

    QAccessibleInterface* parent() const override
    {
        return QAccessible::queryAccessibleInterface(m_view);
    }

    QString text(QAccessible::Text type) const override
    {
        if (!isValid())
        {
            return {};
        }
        const QAbstractItemModel* model = m_view->model();
        switch (type)
        {
            case QAccessible::Name:
            {
                QString name =
                    model->data(m_index, Qt::AccessibleTextRole).toString();
                if (name.isEmpty())
                {
                    name = model->data(m_index, Qt::DisplayRole).toString();
                }
                return name;
            }
            case QAccessible::Description:
                return model->data(m_index, Qt::AccessibleDescriptionRole)
                    .toString();
            default:
                return {};
        }
    }

    void setText(QAccessible::Text, const QString& text) override
    {
        if (!isValid() || !(m_index.flags() & Qt::ItemIsEditable))
        {
            return;
        }
        m_view->model()->setData(m_index, text);
    }

    int columnExtent() const override
    {
        return 1;
    }

    int rowExtent() const override
    {
        return 1;
    }

    QList<QAccessibleInterface*> columnHeaderCells() const override
    {
        return {};
    }

    QList<QAccessibleInterface*> rowHeaderCells() const override
    {
        return {};
    }

    int columnIndex() const override
    {
        return isValid() ? m_index.column() : -1;
    }

    int rowIndex() const override
    {
        return isValid() ? m_index.row() : -1;
    }

    bool isSelected() const override
    {
        return isValid() && m_view->selectionModel() &&
               m_view->selectionModel()->isSelected(m_index);
    }

    QAccessibleInterface* table() const override
    {
        return parent();
    }

    QStringList actionNames() const override
    {
        return {pressAction(), toggleAction(), setFocusAction()};
    }

    QStringList keyBindingsForAction(const QString&) const override
    {
        return {};
    }

    void doAction(const QString& action) override
    {
        if (!isValid())
        {
            return;
        }
        if (action == pressAction())
        {
            if (QAccessibleInterface* parent_iface = table())
            {
                if (QAccessibleTableInterface* table_iface =
                        parent_iface->tableInterface())
                {
                    table_iface->selectRow(m_index.row());
                }
            }
            m_view->setFocus();
            Q_EMIT m_view->activated(m_index);
        }
        else if (action == toggleAction())
        {
            if (QAccessibleInterface* parent_iface = table())
            {
                if (QAccessibleTableInterface* table_iface =
                        parent_iface->tableInterface())
                {
                    if (isSelected())
                    {
                        table_iface->unselectRow(m_index.row());
                    }
                    else
                    {
                        table_iface->selectRow(m_index.row());
                    }
                }
            }
        }
        else if (action == setFocusAction())
        {
            m_view->scrollTo(m_index);
            if (m_view->selectionModel())
            {
                m_view->selectionModel()->setCurrentIndex(
                    m_index, QItemSelectionModel::NoUpdate);
            }
            m_view->setFocus();
        }
    }

    const QPersistentModelIndex& modelIndex() const
    {
        return m_index;
    }

private:
    QPointer<QAbstractItemView> m_view;
    QPersistentModelIndex m_index;
};

class AccessibleInstanceView final : public QAccessibleTableInterface,
                                     public QAccessibleSelectionInterface,
                                     public QAccessibleWidget
{
public:
    explicit AccessibleInstanceView(QWidget* widget)
        : QAccessibleWidget(widget, QAccessible::List)
    {
        Q_ASSERT(view());
    }

    ~AccessibleInstanceView() override
    {
        clearChildCache();
    }

    bool isValid() const override
    {
        return QAccessibleWidget::isValid() && view() != nullptr;
    }

    void* interface_cast(QAccessible::InterfaceType type) override
    {
        if (type == QAccessible::SelectionInterface)
        {
            return static_cast<QAccessibleSelectionInterface*>(this);
        }
        if (type == QAccessible::TableInterface)
        {
            return static_cast<QAccessibleTableInterface*>(this);
        }
        return QAccessibleWidget::interface_cast(type);
    }

    QAccessibleInterface* childAt(int x, int y) const override
    {
        QAbstractItemView* item_view = view();
        if (!item_view)
        {
            return nullptr;
        }
        const QPoint viewport_offset =
            item_view->viewport()->mapTo(item_view, QPoint(0, 0));
        const QPoint index_position =
            item_view->mapFromGlobal(QPoint(x, y) - viewport_offset);
        return child(logicalIndex(item_view->indexAt(index_position)));
    }

    QAccessibleInterface* focusChild() const override
    {
        QAbstractItemView* item_view = view();
        if (!item_view)
        {
            return nullptr;
        }
        const QModelIndex current = item_view->currentIndex();
        if (!current.isValid())
        {
            return QAccessibleWidget::focusChild();
        }
        return child(logicalIndex(current));
    }

    int childCount() const override
    {
        return columnCount() > 0 ? rowCount() : 0;
    }

    int indexOfChild(const QAccessibleInterface* iface) const override
    {
        const AccessibleInstanceViewItem* item = asItem(iface);
        if (!item)
        {
            return -1;
        }
        return logicalIndex(item->modelIndex());
    }

    QAccessibleInterface* child(int index) const override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->model() || index < 0 ||
            index >= childCount())
        {
            return nullptr;
        }

        const auto iter = m_child_to_id.constFind(index);
        if (iter != m_child_to_id.constEnd())
        {
            QAccessibleInterface* cached =
                QAccessible::accessibleInterface(iter.value());
            if (cached && cached->isValid() && indexOfChild(cached) == index)
            {
                return cached;
            }
            QAccessible::deleteAccessibleInterface(iter.value());
            m_child_to_id.remove(index);
        }

        const QModelIndex model_index =
            item_view->model()->index(index, 0, item_view->rootIndex());
        if (Q_UNLIKELY(!model_index.isValid()))
        {
            qCWarning(lcLauncher,
                      "AccessibleInstanceView::child: Invalid index at: %d",
                      index);
            return nullptr;
        }
        QAccessibleInterface* iface =
            new AccessibleInstanceViewItem(item_view, model_index);
        QAccessible::registerAccessibleInterface(iface);
        m_child_to_id.insert(index, QAccessible::uniqueId(iface));
        return iface;
    }

    QAccessibleInterface* cellAt(int row, int column) const override
    {
        return column == 0 ? child(row) : nullptr;
    }

    QAccessibleInterface* caption() const override
    {
        return nullptr;
    }

    QAccessibleInterface* summary() const override
    {
        return nullptr;
    }

    QString columnDescription(int column) const override
    {
        QAbstractItemView* item_view = view();
        if (column != 0 || !item_view || !item_view->model())
        {
            return {};
        }
        return item_view->model()->headerData(0, Qt::Horizontal).toString();
    }

    QString rowDescription(int row) const override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->model())
        {
            return {};
        }
        return item_view->model()->headerData(row, Qt::Vertical).toString();
    }

    int columnCount() const override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->model())
        {
            return 0;
        }
        return item_view->model()->columnCount(item_view->rootIndex()) > 0 ? 1
                                                                           : 0;
    }

    int rowCount() const override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->model())
        {
            return 0;
        }
        return item_view->model()->rowCount(item_view->rootIndex());
    }

    int selectedCellCount() const override
    {
        return selectedRowCount();
    }

    int selectedColumnCount() const override
    {
        return isColumnSelected(0) ? 1 : 0;
    }

    int selectedRowCount() const override
    {
        return static_cast<int>(selectedRows().size());
    }

    QList<QAccessibleInterface*> selectedCells() const override
    {
        const QList<int> rows = selectedRows();
        QList<QAccessibleInterface*> cells;
        cells.reserve(rows.size());
        for (const int row : rows)
        {
            if (QAccessibleInterface* cell = child(row))
            {
                cells.append(cell);
            }
        }
        return cells;
    }

    QList<int> selectedColumns() const override
    {
        return isColumnSelected(0) ? QList<int>{0} : QList<int>{};
    }

    QList<int> selectedRows() const override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->selectionModel())
        {
            return {};
        }
        const QModelIndexList indexes =
            item_view->selectionModel()->selectedIndexes();
        QList<int> rows;
        rows.reserve(indexes.size());
        for (const QModelIndex& index : indexes)
        {
            const int row = logicalIndex(index);
            if (row >= 0)
            {
                rows.append(row);
            }
        }
        return rows;
    }

    bool isColumnSelected(int column) const override
    {
        QAbstractItemView* item_view = view();
        return column == 0 && item_view && item_view->selectionModel() &&
               item_view->selectionModel()->isColumnSelected(
                   0, item_view->rootIndex());
    }

    bool isRowSelected(int row) const override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->model() || !item_view->selectionModel())
        {
            return false;
        }
        const QModelIndex index =
            item_view->model()->index(row, 0, item_view->rootIndex());
        return index.isValid() && item_view->selectionModel()->isSelected(index);
    }

    bool selectRow(int row) override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->model() || !item_view->selectionModel())
        {
            return false;
        }
        const QModelIndex index =
            item_view->model()->index(row, 0, item_view->rootIndex());
        const auto mode = item_view->selectionMode();
        if (!index.isValid() || mode == QAbstractItemView::NoSelection)
        {
            return false;
        }

        QItemSelectionModel::SelectionFlags flags =
            QItemSelectionModel::Select | QItemSelectionModel::Rows;
        if (mode == QAbstractItemView::SingleSelection)
        {
            flags |= QItemSelectionModel::Clear;
        }
        else if (mode == QAbstractItemView::ContiguousSelection &&
                 (row == 0 || !isRowSelected(row - 1)) &&
                 !isRowSelected(row + 1))
        {
            item_view->clearSelection();
        }

        item_view->selectionModel()->setCurrentIndex(index, flags);
        item_view->scrollTo(index);
        return true;
    }

    bool selectColumn(int column) override
    {
        QAbstractItemView* item_view = view();
        if (column != 0 || !item_view || !item_view->model() ||
            !item_view->selectionModel())
        {
            return false;
        }
        if (rowCount() == 1)
        {
            return selectRow(0);
        }
        const auto mode = item_view->selectionMode();
        if (mode == QAbstractItemView::NoSelection ||
            mode == QAbstractItemView::SingleSelection)
        {
            return false;
        }
        return selectAll();
    }

    bool unselectRow(int row) override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->model() || !item_view->selectionModel())
        {
            return false;
        }
        const QModelIndex index =
            item_view->model()->index(row, 0, item_view->rootIndex());
        const auto mode = item_view->selectionMode();
        if (!index.isValid() || mode == QAbstractItemView::NoSelection)
        {
            return false;
        }
        if ((mode == QAbstractItemView::SingleSelection ||
             mode == QAbstractItemView::ContiguousSelection) &&
            selectedRowCount() <= 1)
        {
            return false;
        }

        item_view->selectionModel()->select(
            index, QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
        return true;
    }

    bool unselectColumn(int column) override
    {
        QAbstractItemView* item_view = view();
        if (column != 0 || !item_view || !item_view->selectionModel())
        {
            return false;
        }
        const auto mode = item_view->selectionMode();
        if (mode == QAbstractItemView::NoSelection)
        {
            return false;
        }
        if ((mode == QAbstractItemView::SingleSelection ||
             mode == QAbstractItemView::ContiguousSelection) &&
            selectedRowCount() <= 1)
        {
            return false;
        }
        return clear();
    }

    int selectedItemCount() const override
    {
        return selectedRowCount();
    }

    QList<QAccessibleInterface*> selectedItems() const override
    {
        return selectedCells();
    }

    bool isSelected(QAccessibleInterface* child) const override
    {
        const AccessibleInstanceViewItem* item = asItem(child);
        return item && item->isSelected();
    }

    bool select(QAccessibleInterface* child) override
    {
        const AccessibleInstanceViewItem* item = asItem(child);
        return item && selectRow(item->rowIndex());
    }

    bool unselect(QAccessibleInterface* child) override
    {
        const AccessibleInstanceViewItem* item = asItem(child);
        return item && unselectRow(item->rowIndex());
    }

    bool selectAll() override
    {
        QAbstractItemView* item_view = view();
        if (!item_view)
        {
            return false;
        }
        item_view->selectAll();
        return true;
    }

    bool clear() override
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->selectionModel())
        {
            return false;
        }
        item_view->selectionModel()->clearSelection();
        return true;
    }

    void modelChange(QAccessibleTableModelChangeEvent* event) override
    {
        if (m_child_to_id.isEmpty())
        {
            return;
        }

        switch (event->modelChangeType())
        {
            case QAccessibleTableModelChangeEvent::ModelReset:
                clearChildCache();
                break;

            case QAccessibleTableModelChangeEvent::RowsInserted:
            case QAccessibleTableModelChangeEvent::ColumnsInserted:
            case QAccessibleTableModelChangeEvent::RowsRemoved:
            case QAccessibleTableModelChangeEvent::ColumnsRemoved:
            {
                ChildCache rebuilt;
                for (const QAccessible::Id id : std::as_const(m_child_to_id))
                {
                    const QAccessibleInterface* iface =
                        QAccessible::accessibleInterface(id);
                    if (!iface)
                    {
                        continue;
                    }
                    const int row = indexOfChild(iface);
                    if (row >= 0)
                    {
                        rebuilt.insert(row, id);
                    }
                    else
                    {
                        QAccessible::deleteAccessibleInterface(id);
                    }
                }
                m_child_to_id = std::move(rebuilt);
                break;
            }

            case QAccessibleTableModelChangeEvent::DataChanged:
                break;
        }
    }

private:
    using ChildCache = QHash<int, QAccessible::Id>;
    mutable ChildCache m_child_to_id;

    QAbstractItemView* view() const
    {
        return qobject_cast<QAbstractItemView*>(object());
    }

    int logicalIndex(const QModelIndex& index) const
    {
        QAbstractItemView* item_view = view();
        if (!item_view || !item_view->model() || !index.isValid() ||
            index.column() != 0)
        {
            return -1;
        }
        return index.row();
    }

    const AccessibleInstanceViewItem* asItem(
        const QAccessibleInterface* child) const
    {
        if (!child || child->parent() != this ||
            child->role() != QAccessible::ListItem)
        {
            return nullptr;
        }
        return static_cast<const AccessibleInstanceViewItem*>(child);
    }

    void clearChildCache()
    {
        for (const QAccessible::Id id : std::as_const(m_child_to_id))
        {
            QAccessible::deleteAccessibleInterface(id);
        }
        m_child_to_id.clear();
    }
};

}  // namespace

QAccessibleInterface* groupViewAccessibleFactory(const QString& classname,
                                                 QObject* object)
{
    if (!object || !object->isWidgetType())
    {
        return nullptr;
    }
    if (classname == QLatin1String("InstanceView"))
    {
        return new AccessibleInstanceView(static_cast<QWidget*>(object));
    }
    return nullptr;
}

#endif /* !QT_NO_ACCESSIBILITY */
