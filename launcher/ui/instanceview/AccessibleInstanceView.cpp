#include "InstanceView.h"
#include "Logging.h"
#include "AccessibleInstanceView.h"
#include "AccessibleInstanceView_p.h"

#include <QVariant>
#include <QAccessible>
#include <QAbstractItemModel>
#include <QDebug>
#include <QItemSelectionModel>
#include <QPoint>
#include <QWidget>
#include <utility>

#ifndef QT_NO_ACCESSIBILITY

QAccessibleInterface* groupViewAccessibleFactory(const QString& classname,
                                                 QObject* object)
{
    QAccessibleInterface* iface = 0;
    if (!object || !object->isWidgetType())
    {
        return iface;
    }

    QWidget* widget = static_cast<QWidget*>(object);

    if (classname == QLatin1String("InstanceView"))
    {
        iface = new AccessibleInstanceView(widget);
    }
    return iface;
}

QAbstractItemView* AccessibleInstanceView::view() const
{
    return qobject_cast<QAbstractItemView*>(object());
}

int AccessibleInstanceView::logicalIndex(const QModelIndex& index) const
{
    if (!view() || !view()->model() || !index.isValid() || index.column() != 0)
    {
        return -1;
    }
    return index.row();
}

AccessibleInstanceView::AccessibleInstanceView(QWidget* widget)
    : QAccessibleWidget(widget, QAccessible::List)
{
    Q_ASSERT(view());
}

bool AccessibleInstanceView::isValid() const
{
    return QAccessibleWidget::isValid() && view() != nullptr;
}

AccessibleInstanceView::~AccessibleInstanceView()
{
    for (QAccessible::Id id : std::as_const(childToId))
    {
        QAccessible::deleteAccessibleInterface(id);
    }
}

QAccessibleInterface* AccessibleInstanceView::cellAt(int row, int column) const
{
    if (!view() || !view()->model())
    {
        return 0;
    }

    const QModelIndex index =
        view()->model()->index(row, column, view()->rootIndex());
    if (Q_UNLIKELY(!index.isValid()))
    {
        qCWarning(lcLauncher) << "AccessibleInstanceView::cellAt: invalid index: " << index
                   << " for " << view();
        return 0;
    }

    return child(logicalIndex(index));
}

QAccessibleInterface* AccessibleInstanceView::caption() const
{
    return 0;
}

QString AccessibleInstanceView::columnDescription(int column) const
{
    if (!view() || !view()->model())
    {
        return QString();
    }

    return view()->model()->headerData(column, Qt::Horizontal).toString();
}

int AccessibleInstanceView::columnCount() const
{
    if (!view() || !view()->model())
    {
        return 0;
    }
    return qMin(1, view()->model()->columnCount(view()->rootIndex()));
}

int AccessibleInstanceView::rowCount() const
{
    if (!view() || !view()->model())
    {
        return 0;
    }
    return view()->model()->rowCount(view()->rootIndex());
}

int AccessibleInstanceView::selectedCellCount() const
{
    if (!view() || !view()->selectionModel())
    {
        return 0;
    }
    return view()->selectionModel()->selectedIndexes().count();
}

int AccessibleInstanceView::selectedColumnCount() const
{
    if (!view() || !view()->selectionModel())
    {
        return 0;
    }
    return view()->selectionModel()->selectedColumns().count();
}

int AccessibleInstanceView::selectedRowCount() const
{
    if (!view() || !view()->selectionModel())
    {
        return 0;
    }
    return view()->selectionModel()->selectedRows().count();
}

QString AccessibleInstanceView::rowDescription(int row) const
{
    if (!view() || !view()->model())
    {
        return QString();
    }
    return view()->model()->headerData(row, Qt::Vertical).toString();
}

QList<QAccessibleInterface*> AccessibleInstanceView::selectedCells() const
{
    QList<QAccessibleInterface*> cells;
    if (!view() || !view()->selectionModel())
    {
        return cells;
    }
    const QModelIndexList selected_indexes =
        view()->selectionModel()->selectedIndexes();
    cells.reserve(selected_indexes.size());
    for (const QModelIndex& index : selected_indexes)
    {
        if (QAccessibleInterface* cell = child(logicalIndex(index)))
        {
            cells.append(cell);
        }
    }
    return cells;
}

QList<int> AccessibleInstanceView::selectedColumns() const
{
    if (!view() || !view()->selectionModel())
    {
        return QList<int>();
    }

    const QModelIndexList selected_columns =
        view()->selectionModel()->selectedColumns();

    QList<int> columns;
    columns.reserve(selected_columns.size());
    for (const QModelIndex& index : selected_columns)
    {
        columns.append(index.column());
    }

    return columns;
}

QList<int> AccessibleInstanceView::selectedRows() const
{
    if (!view() || !view()->selectionModel())
    {
        return QList<int>();
    }

    QList<int> rows;

    const QModelIndexList selected_rows =
        view()->selectionModel()->selectedRows();

    rows.reserve(selected_rows.size());
    for (const QModelIndex& index : selected_rows)
    {
        rows.append(index.row());
    }

    return rows;
}

QAccessibleInterface* AccessibleInstanceView::summary() const
{
    return 0;
}

bool AccessibleInstanceView::isColumnSelected(int column) const
{
    if (!view() || !view()->selectionModel())
    {
        return false;
    }

    return view()->selectionModel()->isColumnSelected(column, QModelIndex());
}

bool AccessibleInstanceView::isRowSelected(int row) const
{
    if (!view() || !view()->selectionModel())
    {
        return false;
    }

    return view()->selectionModel()->isRowSelected(row, QModelIndex());
}

bool AccessibleInstanceView::selectRow(int row)
{
    if (!view() || !view()->model() || !view()->selectionModel())
    {
        return false;
    }
    const QModelIndex index =
        view()->model()->index(row, 0, view()->rootIndex());

    if (!index.isValid() ||
        view()->selectionBehavior() == QAbstractItemView::SelectColumns)
    {
        return false;
    }

    QItemSelectionModel::SelectionFlags selection_flags =
        QItemSelectionModel::Select | QItemSelectionModel::Rows;
    switch (view()->selectionMode())
    {
        case QAbstractItemView::NoSelection:
        {
            return false;
        }
        case QAbstractItemView::SingleSelection:
        {
            if (view()->selectionBehavior() != QAbstractItemView::SelectRows &&
                columnCount() > 1)
            {
                return false;
            }
            selection_flags |= QItemSelectionModel::Clear;
            break;
        }
        case QAbstractItemView::ContiguousSelection:
        {
            if ((!row || !view()->selectionModel()->isRowSelected(
                             row - 1, view()->rootIndex())) &&
                !view()->selectionModel()->isRowSelected(row + 1,
                                                         view()->rootIndex()))
            {
                view()->clearSelection();
            }
            break;
        }
        case QAbstractItemView::MultiSelection:
        case QAbstractItemView::ExtendedSelection:
            break;
    }

    view()->selectionModel()->setCurrentIndex(index, selection_flags);
    view()->scrollTo(index);
    return true;
}

bool AccessibleInstanceView::selectColumn(int column)
{
    if (!view() || !view()->model() || !view()->selectionModel())
    {
        return false;
    }
    const QModelIndex index =
        view()->model()->index(0, column, view()->rootIndex());

    if (!index.isValid() ||
        view()->selectionBehavior() == QAbstractItemView::SelectRows)
    {
        return false;
    }

    switch (view()->selectionMode())
    {
        case QAbstractItemView::NoSelection:
        {
            return false;
        }
        case QAbstractItemView::SingleSelection:
        {
            if (view()->selectionBehavior() !=
                    QAbstractItemView::SelectColumns &&
                rowCount() > 1)
            {
                return false;
            }
            [[fallthrough]];
        }
        case QAbstractItemView::ContiguousSelection:
        {
            if ((!column || !view()->selectionModel()->isColumnSelected(
                                column - 1, view()->rootIndex())) &&
                !view()->selectionModel()->isColumnSelected(
                    column + 1, view()->rootIndex()))
            {
                view()->clearSelection();
            }
            break;
        }
        default:
        {
            break;
        }
    }

    view()->selectionModel()->select(
        index, QItemSelectionModel::Select | QItemSelectionModel::Columns);
    return true;
}

bool AccessibleInstanceView::unselectRow(int row)
{
    if (!view() || !view()->model() || !view()->selectionModel())
    {
        return false;
    }

    const QModelIndex index =
        view()->model()->index(row, 0, view()->rootIndex());
    if (!index.isValid())
    {
        return false;
    }

    QItemSelection selection(index, index);
    auto* selection_model = view()->selectionModel();

    switch (const auto selection_type = view()->selectionMode())
    {
        case QAbstractItemView::SingleSelection:
            // no unselect
            if (selectedRowCount() == 1)
            {
                return false;
            }
            break;
        case QAbstractItemView::ContiguousSelection:
        {
            // no unselect
            if (selectedRowCount() == 1)
            {
                return false;
            }

            if ((!row ||
                 selection_model->isRowSelected(row - 1, view()->rootIndex())) &&
                selection_model->isRowSelected(row + 1, view()->rootIndex()))
            {
                // If there are rows selected both up the current row and down
                // the current rown, the ones which are down the current row
                // will be deselected
                selection = QItemSelection(
                    index, view()->model()->index(rowCount() - 1, 0,
                                                  view()->rootIndex()));
            }
            break;
        }
        case QAbstractItemView::NoSelection:
            break;
        default:
        {
            // FIXME: See if MultiSelection / ExtendedSelection need to be
            // handled
            qCWarning(lcLauncher) << "Unhandled QAbstractItemView selection type!"
                       << selection_type;
            break;
        }
    }

    selection_model->select(
        selection, QItemSelectionModel::Deselect | QItemSelectionModel::Rows);
    return true;
}

bool AccessibleInstanceView::unselectColumn(int column)
{
    if (!view())
    {
        return false;
    }
    auto* model = view()->model();
    if (!model || !view()->selectionModel())
    {
        return false;
    }

    const QModelIndex index = model->index(0, column, view()->rootIndex());
    if (!index.isValid())
    {
        return false;
    }

    QItemSelection selection(index, index);

    switch (view()->selectionMode())
    {
        case QAbstractItemView::SingleSelection:
        {
            // In SingleSelection and ContiguousSelection once an item
            // is selected, there's no way for the user to unselect all items
            if (selectedColumnCount() == 1)
            {
                return false;
            }
            break;
        }
        case QAbstractItemView::ContiguousSelection:
            if (selectedColumnCount() == 1)
            {
                return false;
            }

            if ((!column || view()->selectionModel()->isColumnSelected(
                                column - 1, view()->rootIndex())) &&
                view()->selectionModel()->isColumnSelected(column + 1,
                                                           view()->rootIndex()))
            {
                // If there are columns selected both at the left of the current
                // row and at the right of the current row, the ones which are
                // at the right will be deselected
                selection = QItemSelection(
                    index,
                    model->index(0, columnCount() - 1, view()->rootIndex()));
            }
            break;
        default:
            break;
    }

    view()->selectionModel()->select(
        selection,
        QItemSelectionModel::Deselect | QItemSelectionModel::Columns);
    return true;
}

int AccessibleInstanceView::selectedItemCount() const
{
    return selectedCellCount();
}

QList<QAccessibleInterface*> AccessibleInstanceView::selectedItems() const
{
    return selectedCells();
}

bool AccessibleInstanceView::isSelected(QAccessibleInterface* childItem) const
{
    if (!childItem || childItem->parent() != this)
    {
        return false;
    }
    if (const QAccessibleTableCellInterface* cell =
            childItem->tableCellInterface())
    {
        return cell->isSelected();
    }
    return false;
}

bool AccessibleInstanceView::select(QAccessibleInterface* childItem)
{
    if (!childItem || childItem->parent() != this ||
        !childItem->tableCellInterface())
    {
        return false;
    }
    if (childItem->role() == QAccessible::Cell ||
        childItem->role() == QAccessible::ListItem)
    {
        auto* cell = static_cast<AccessibleInstanceViewItem*>(
            childItem->tableCellInterface());
        cell->selectCell();
        return true;
    }
    return false;
}

bool AccessibleInstanceView::unselect(QAccessibleInterface* childItem)
{
    if (!childItem || childItem->parent() != this ||
        !childItem->tableCellInterface())
    {
        return false;
    }
    if (childItem->role() == QAccessible::Cell ||
        childItem->role() == QAccessible::ListItem)
    {
        auto* cell = static_cast<AccessibleInstanceViewItem*>(
            childItem->tableCellInterface());
        cell->unselectCell();
        return true;
    }
    return false;
}

bool AccessibleInstanceView::selectAll()
{
    if (!view())
    {
        return false;
    }
    view()->selectAll();
    return true;
}

bool AccessibleInstanceView::clear()
{
    if (!view() || !view()->selectionModel())
    {
        return false;
    }
    view()->selectionModel()->clearSelection();
    return true;
}

QAccessibleInterface* AccessibleInstanceView::childAt(int x, int y) const
{
    if (!view())
    {
        return nullptr;
    }
    const QPoint viewport_offset =
        view()->viewport()->mapTo(view(), QPoint(0, 0));
    const QPoint index_position =
        view()->mapFromGlobal(QPoint(x, y) - viewport_offset);

    const QModelIndex index = view()->indexAt(index_position);
    if (index.isValid())
    {
        return child(logicalIndex(index));
    }
    return nullptr;
}

QAccessibleInterface* AccessibleInstanceView::focusChild() const
{
    if (!view())
    {
        return nullptr;
    }
    const QModelIndex current = view()->currentIndex();
    if (!current.isValid())
    {
        return QAccessibleWidget::focusChild();
    }
    return child(logicalIndex(current));
}

int AccessibleInstanceView::childCount() const
{
    if (!view() || !view()->model() || columnCount() <= 0)
    {
        return 0;
    }
    return rowCount();
}

int AccessibleInstanceView::indexOfChild(
    const QAccessibleInterface* iface) const
{
    if (!view() || !view()->model() || !iface)
    {
        return -1;
    }
    const QAccessibleInterface* parent = iface->parent();
    if (!parent || parent->object() != view())
    {
        return -1;
    }

    Q_ASSERT(iface->role() !=
             QAccessible::TreeItem);  // should be handled by tree class
    if (iface->role() == QAccessible::Cell ||
        iface->role() == QAccessible::ListItem)
    {
        const AccessibleInstanceViewItem* cell =
            static_cast<const AccessibleInstanceViewItem*>(iface);
        return logicalIndex(cell->m_index);
    }
    else
    {
        qCWarning(lcLauncher) << "AccessibleInstanceView::indexOfChild has a child with "
                      "unknown role..."
                   << iface->role() << iface->text(QAccessible::Name);
    }
    // FIXME: we are in denial of our children. this should stop.
    return -1;
}

QAccessibleInterface* AccessibleInstanceView::child(int index) const
{
    if (!view() || !view()->model() || index < 0 || index >= childCount())
    {
        return nullptr;
    }

    const auto id = childToId.constFind(index);
    if (id != childToId.constEnd())
    {
        QAccessibleInterface* cached =
            QAccessible::accessibleInterface(id.value());
        if (cached && cached->isValid() && indexOfChild(cached) == index)
        {
            return cached;
        }
        QAccessible::deleteAccessibleInterface(id.value());
        childToId.remove(index);
    }

    const QModelIndex model_index =
        view()->model()->index(index, 0, view()->rootIndex());
    if (Q_UNLIKELY(!model_index.isValid()))
    {
        qCWarning(lcLauncher,
                  "AccessibleInstanceView::child: Invalid index at: %d", index);
        return nullptr;
    }
    QAccessibleInterface* iface =
        new AccessibleInstanceViewItem(view(), model_index);

    QAccessible::registerAccessibleInterface(iface);
    childToId.insert(index, QAccessible::uniqueId(iface));
    return iface;
}

void* AccessibleInstanceView::interface_cast(QAccessible::InterfaceType type)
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

void AccessibleInstanceView::modelChange(
    QAccessibleTableModelChangeEvent* event)
{
    // if there is no cache yet, we don't update anything
    if (childToId.isEmpty())
    {
        return;
    }

    switch (event->modelChangeType())
    {
        case QAccessibleTableModelChangeEvent::ModelReset:
            for (QAccessible::Id id : std::as_const(childToId))
            {
                QAccessible::deleteAccessibleInterface(id);
            }
            childToId.clear();
            break;

        // rows are inserted: move every row after that
        case QAccessibleTableModelChangeEvent::RowsInserted:
        case QAccessibleTableModelChangeEvent::ColumnsInserted:
        {
            ChildCache new_cache;
            ChildCache::ConstIterator iter = childToId.constBegin();

            while (iter != childToId.constEnd())
            {
                const QAccessible::Id id = iter.value();
                const QAccessibleInterface* iface =
                    QAccessible::accessibleInterface(id);
                if (!iface)
                {
                    ++iter;
                    continue;
                }
                const int child_index = indexOfChild(iface);
                if (child_index >= 0)
                {
                    new_cache.insert(child_index, id);
                }
                else
                {
                    QAccessible::deleteAccessibleInterface(id);
                }
                ++iter;
            }
            childToId = new_cache;
            break;
        }

        case QAccessibleTableModelChangeEvent::ColumnsRemoved:
        case QAccessibleTableModelChangeEvent::RowsRemoved:
        {
            ChildCache new_cache;
            ChildCache::ConstIterator iter = childToId.constBegin();
            while (iter != childToId.constEnd())
            {
                const QAccessible::Id id = iter.value();
                QAccessibleInterface* iface =
                    QAccessible::accessibleInterface(id);
                if (!iface)
                {
                    ++iter;
                    continue;
                }
                if (iface->role() == QAccessible::Cell ||
                    iface->role() == QAccessible::ListItem)
                {
                    Q_ASSERT(iface->tableCellInterface());
                    AccessibleInstanceViewItem* cell =
                        static_cast<AccessibleInstanceViewItem*>(
                            iface->tableCellInterface());
                    // Since it is a QPersistentModelIndex, we only need to
                    // check if it is valid
                    if (cell->m_index.isValid())
                    {
                        const int child_index = indexOfChild(cell);
                        if (child_index >= 0)
                        {
                            new_cache.insert(child_index, id);
                        }
                        else
                        {
                            QAccessible::deleteAccessibleInterface(id);
                        }
                    }
                    else
                    {
                        QAccessible::deleteAccessibleInterface(id);
                    }
                }
                ++iter;
            }
            childToId = new_cache;
            break;
        }

        case QAccessibleTableModelChangeEvent::DataChanged:
            // nothing to do in this case
            break;
    }
}

// TABLE CELL

AccessibleInstanceViewItem::AccessibleInstanceViewItem(
    QAbstractItemView* itemview, const QModelIndex& index)
    : view(itemview), m_index(index)
{
    if (Q_UNLIKELY(!index.isValid()))
    {
        qCWarning(lcLauncher) << "AccessibleInstanceViewItem::AccessibleInstanceViewItem "
                      "with invalid index: "
                   << index;
    }
}

void* AccessibleInstanceViewItem::interface_cast(
    QAccessible::InterfaceType type)
{
    if (type == QAccessible::TableCellInterface)
    {
        return static_cast<QAccessibleTableCellInterface*>(this);
    }
    if (type == QAccessible::ActionInterface)
    {
        return static_cast<QAccessibleActionInterface*>(this);
    }
    return 0;
}

int AccessibleInstanceViewItem::columnExtent() const
{
    return 1;
}
int AccessibleInstanceViewItem::rowExtent() const
{
    return 1;
}

QList<QAccessibleInterface*> AccessibleInstanceViewItem::rowHeaderCells() const
{
    return {};
}

QList<QAccessibleInterface*> AccessibleInstanceViewItem::columnHeaderCells()
    const
{
    return {};
}

int AccessibleInstanceViewItem::columnIndex() const
{
    if (!isValid())
    {
        return -1;
    }

    return m_index.column();
}

int AccessibleInstanceViewItem::rowIndex() const
{
    if (!isValid())
    {
        return -1;
    }

    return m_index.row();
}

bool AccessibleInstanceViewItem::isSelected() const
{
    if (!isValid() || !view->selectionModel())
    {
        return false;
    }

    return view->selectionModel()->isSelected(m_index);
}

QStringList AccessibleInstanceViewItem::actionNames() const
{
    QStringList names;
    names << pressAction() << toggleAction() << setFocusAction();
    return names;
}

void AccessibleInstanceViewItem::doAction(const QString& action)
{
    if (!isValid())
    {
        return;
    }
    if (action == pressAction())
    {
        selectCell();
        view->setFocus();
        Q_EMIT view->activated(m_index);
    }
    else if (action == toggleAction())
    {
        if (isSelected())
        {
            unselectCell();
        }
        else
        {
            selectCell();
        }
    }
    else if (action == setFocusAction())
    {
        view->scrollTo(m_index);
        if (view->selectionModel())
        {
            view->selectionModel()->setCurrentIndex(
                m_index, QItemSelectionModel::NoUpdate);
        }
        view->setFocus();
    }
}

QStringList AccessibleInstanceViewItem::keyBindingsForAction(
    const QString&) const
{
    return QStringList();
}

void AccessibleInstanceViewItem::selectCell()
{
    if (!isValid() || !view->selectionModel())
    {
        return;
    }
    const QAbstractItemView::SelectionMode selection_mode =
        view->selectionMode();
    if (selection_mode == QAbstractItemView::NoSelection)
    {
        return;
    }

    QAccessibleInterface* table_iface = table();
    QAccessibleTableInterface* cell_table =
        table_iface ? table_iface->tableInterface() : nullptr;

    switch (view->selectionBehavior())
    {
        case QAbstractItemView::SelectItems:
            break;
        case QAbstractItemView::SelectColumns:
            if (cell_table)
            {
                cell_table->selectColumn(m_index.column());
            }
            return;
        case QAbstractItemView::SelectRows:
            if (cell_table)
            {
                cell_table->selectRow(m_index.row());
            }
            return;
    }

    const QItemSelectionModel::SelectionFlags selection_flags =
        selection_mode == QAbstractItemView::SingleSelection
            ? QItemSelectionModel::ClearAndSelect
            : QItemSelectionModel::Select;
    view->selectionModel()->setCurrentIndex(m_index, selection_flags);
    view->scrollTo(m_index);
}

void AccessibleInstanceViewItem::unselectCell()
{
    if (!isValid() || !view->selectionModel())
    {
        return;
    }
    const QAbstractItemView::SelectionMode selection_mode =
        view->selectionMode();
    if (selection_mode == QAbstractItemView::NoSelection)
    {
        return;
    }

    QAccessibleInterface* table_iface = table();
    QAccessibleTableInterface* cell_table =
        table_iface ? table_iface->tableInterface() : nullptr;

    switch (view->selectionBehavior())
    {
        case QAbstractItemView::SelectItems:
            break;
        case QAbstractItemView::SelectColumns:
            if (cell_table)
            {
                cell_table->unselectColumn(m_index.column());
            }
            return;
        case QAbstractItemView::SelectRows:
            if (cell_table)
            {
                cell_table->unselectRow(m_index.row());
            }
            return;
    }

    // If the mode is not MultiSelection or ExtendedSelection and only
    // one cell is selected it cannot be unselected by the user
    if ((selection_mode != QAbstractItemView::MultiSelection) &&
        (selection_mode != QAbstractItemView::ExtendedSelection) &&
        (view->selectionModel()->selectedIndexes().count() <= 1))
    {
        return;
    }

    view->selectionModel()->select(m_index, QItemSelectionModel::Deselect);
}

QAccessibleInterface* AccessibleInstanceViewItem::table() const
{
    return QAccessible::queryAccessibleInterface(view);
}

QAccessible::Role AccessibleInstanceViewItem::role() const
{
    return QAccessible::ListItem;
}

QAccessible::State AccessibleInstanceViewItem::state() const
{
    QAccessible::State item_state;
    if (!isValid())
    {
        return item_state;
    }

    const QRect item_rect = rect();
    if (item_rect.isEmpty() || !view->isVisible())
    {
        item_state.invisible = true;
    }
    else
    {
        QRect viewport_global = view->viewport()->rect();
        viewport_global.translate(view->viewport()->mapToGlobal(QPoint(0, 0)));
        if (!viewport_global.intersects(item_rect))
        {
            item_state.offscreen = true;
        }
    }

    if (const QItemSelectionModel* selection_model = view->selectionModel())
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
        if (view->selectionMode() == QAbstractItemView::MultiSelection)
        {
            item_state.multiSelectable = true;
        }
        if (view->selectionMode() == QAbstractItemView::ExtendedSelection)
        {
            item_state.extSelectable = true;
        }
    }
    return item_state;
}

QRect AccessibleInstanceViewItem::rect() const
{
    QRect item_rect;
    if (!isValid())
    {
        return item_rect;
    }
    item_rect = view->visualRect(m_index);

    if (!item_rect.isNull())
    {
        item_rect.translate(view->viewport()->mapTo(view, QPoint(0, 0)));
        item_rect.translate(view->mapToGlobal(QPoint(0, 0)));
    }
    return item_rect;
}

QString AccessibleInstanceViewItem::text(QAccessible::Text type) const
{
    QString value;
    if (!isValid())
    {
        return value;
    }
    const QAbstractItemModel* model = view->model();
    switch (type)
    {
        case QAccessible::Name:
            value = model->data(m_index, Qt::AccessibleTextRole).toString();
            if (value.isEmpty())
            {
                value = model->data(m_index, Qt::DisplayRole).toString();
            }
            break;
        case QAccessible::Description:
            value =
                model->data(m_index, Qt::AccessibleDescriptionRole).toString();
            break;
        default:
            break;
    }
    return value;
}

void AccessibleInstanceViewItem::setText(QAccessible::Text /*type*/,
                                         const QString& text)
{
    if (!isValid() || !(m_index.flags() & Qt::ItemIsEditable))
    {
        return;
    }
    view->model()->setData(m_index, text);
}

bool AccessibleInstanceViewItem::isValid() const
{
    return view && view->model() && m_index.isValid();
}

QAccessibleInterface* AccessibleInstanceViewItem::parent() const
{
    return QAccessible::queryAccessibleInterface(view);
}

QAccessibleInterface* AccessibleInstanceViewItem::child(int) const
{
    return 0;
}

#endif /* !QT_NO_ACCESSIBILITY */
