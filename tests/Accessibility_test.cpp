// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <QAbstractButton>
#include <QAccessible>
#include <QAction>
#include <QApplication>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QPushButton>
#include <QSignalSpy>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStatusBar>
#include <QTest>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <ui/dialogs/MSALoginDialog.h>
#include <ui/dialogs/ModrinthSourceDialog.h>
#include <ui/dialogs/UntrustedModsDialog.h>
#include <ui/instanceview/AccessibleInstanceView.h>
#include <ui/instanceview/InstanceDelegate.h>
#include <ui/instanceview/InstanceView.h>
#include <ui/pages/instance/StoragePage.h>
#include <ui/widgets/CustomCommands.h>
#include <ui/widgets/LabeledToolButton.h>
#include <ui/widgets/WideBar.h>

using namespace Qt::StringLiterals;

namespace
{
bool isTestGroupCollapsed(const QString& group)
{
    return group == "Collapsed"_L1;
}

QStandardItem* makeInstanceItem(const QString& name, const QString& group)
{
    auto* item = new QStandardItem(name);
    item->setData(group, InstanceViewRoles::GroupRole);
    return item;
}

QWidget* nextTabStop(QWidget* start)
{
    QWidget* cur = start->nextInFocusChain();
    while (cur && cur != start)
    {
        if ((cur->focusPolicy() & Qt::TabFocus) && cur->isEnabled())
        {
            return cur;
        }
        cur = cur->nextInFocusChain();
    }
    return nullptr;
}
}  // namespace

class AccessibilityTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testInstanceViewAccessibility()
    {
        QAccessible::installFactory(groupViewAccessibleFactory);
        QAccessible::setActive(true);

        QWidget host;
        host.setObjectName(u"TestHost"_s);
        host.resize(180, 140);
        auto* layout = new QVBoxLayout(&host);
        layout->setContentsMargins(0, 0, 0, 0);

        auto* view = new InstanceView(&host);
        view->setObjectName(u"instanceView"_s);
        view->setSelectionMode(QAbstractItemView::SingleSelection);
        view->setItemDelegate(new ListViewDelegate(view));
        view->setSourceOfGroupCollapseStatus(&isTestGroupCollapsed);
        layout->addWidget(view);

        QStandardItemModel model;
        for (int i = 0; i < 8; ++i)
        {
            model.appendRow(
                makeInstanceItem(u"Expanded %1"_s.arg(i), u"Alpha"_s));
        }
        model.appendRow(makeInstanceItem(u"Hidden Item"_s, u"Collapsed"_s));

        view->setModel(&model);
        host.show();
        QCoreApplication::processEvents();
        view->updateGeometries();

        QAccessibleInterface* iface = QAccessible::queryAccessibleInterface(view);
        QVERIFY(iface != nullptr);
        QCOMPARE(iface->role(), QAccessible::List);
        QCOMPARE(iface->text(QAccessible::Name), u"Instances"_s);
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
        QVERIFY(iface->text(QAccessible::Identifier).isEmpty());
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        view->setAccessibleIdentifier(u"custom.instanceView"_s);
        QCOMPARE(iface->text(QAccessible::Identifier),
                 u"custom.instanceView"_s);
#endif
#endif
        QVERIFY(iface->state().focusable);
        QVERIFY(iface->tableInterface() != nullptr);
        QVERIFY(iface->selectionInterface() != nullptr);
        QCOMPARE(iface->childCount(), 9);

        // Selecting via QAccessibleSelectionInterface must update currentIndex
        // so MainWindow::instanceChanged enables instance actions.
        QSignalSpy current_spy(view->selectionModel(),
                               &QItemSelectionModel::currentChanged);
        QAccessibleInterface* item1 = iface->child(1);
        QVERIFY(item1 != nullptr);
        QCOMPARE(item1->text(QAccessible::Name), u"Expanded 1"_s);
        QVERIFY(iface->selectionInterface()->clear());
        QVERIFY(iface->selectionInterface()->select(item1));
        QVERIFY(view->selectionModel()->isSelected(model.index(1, 0)));
        QCOMPARE(view->selectionModel()->currentIndex(), model.index(1, 0));
        QVERIFY(current_spy.count() >= 1);
        QCOMPARE(iface->focusChild(), item1);

        // UIA Invoke maps to pressAction(), which must activate the instance.
        QAccessibleActionInterface* action_iface = item1->actionInterface();
        QVERIFY(action_iface != nullptr);
        QVERIFY(action_iface->actionNames().contains(
            QAccessibleActionInterface::pressAction()));
        QSignalSpy activated_spy(view, &QAbstractItemView::activated);
        action_iface->doAction(QAccessibleActionInterface::pressAction());
        QCOMPARE(activated_spy.count(), 1);
        QCOMPARE(activated_spy.at(0).at(0).toModelIndex(), model.index(1, 0));

        // Scrolled-out item in an expanded group must be offscreen, not
        // invisible; item in a collapsed group must be invisible.
        QAccessibleInterface* scrolled_item = iface->child(7);
        QVERIFY(scrolled_item != nullptr);
        const QAccessible::State scrolled_state = scrolled_item->state();
        QVERIFY(!scrolled_state.invisible);
        QVERIFY(scrolled_state.offscreen);

        QAccessibleInterface* collapsed_item = iface->child(8);
        QVERIFY(collapsed_item != nullptr);
        QVERIFY(collapsed_item->state().invisible);

        // Removing rows must refresh cached accessible children.
        model.removeRow(0);
        QCOMPARE(iface->childCount(), 8);
        QAccessibleInterface* new_first = iface->child(0);
        QVERIFY(new_first != nullptr);
        QCOMPARE(new_first->text(QAccessible::Name), u"Expanded 1"_s);

        model.clear();
        QCOMPARE(iface->childCount(), 0);

        QAccessible::removeFactory(groupViewAccessibleFactory);
    }

    void testLabeledToolButtonAccessibility()
    {
        QAccessible::setActive(true);

        LabeledToolButton button;
        button.setObjectName(u"renameButton"_s);
        button.setText(u"Fabric 1.21"_s);

        QCOMPARE(button.text(), u"Fabric 1.21"_s);
        QCOMPARE(button.focusPolicy(), Qt::TabFocus);

        QAccessibleInterface* iface =
            QAccessible::queryAccessibleInterface(&button);
        QVERIFY(iface != nullptr);
        QCOMPARE(iface->role(), QAccessible::Button);
        QCOMPARE(iface->text(QAccessible::Name), u"Fabric 1.21"_s);
        QVERIFY(iface->state().focusable);

        button.setText(u"Renamed Instance"_s);
        QCOMPARE(iface->text(QAccessible::Name), u"Renamed Instance"_s);

        // Long instance names must wrap instead of widening the sidebar.
        button.setText(
            u"All the Mods 10 - Official Modpack With An Extremely Long "
            "Instance Name That Should Wrap Cleanly Inside The Sidebar"_s);
        QVERIFY2(button.sizeHint().width() < 320,
                 qPrintable(QString::number(button.sizeHint().width())));
        QCOMPARE(button.minimumSizeHint().width(), 0);
    }

    void testMainWindowBarsAllowShrinking()
    {
        QMainWindow window;
        window.setCentralWidget(new QWidget(&window));

        auto* news_toolbar = new QToolBar(&window);
        auto* news_label = new QToolButton(news_toolbar);
        news_label->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        QSizePolicy news_policy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        news_policy.setHorizontalStretch(1);
        news_label->setSizePolicy(news_policy);
        news_label->setText(
            u"PolyMC Release Announcement With A Very Long Headline That Must "
            "Not Prevent Shrinking The Main Window On Linux Or macOS"_s);
        auto* more_news = new QAction(u"More news..."_s, &window);
        news_toolbar->addWidget(news_label);
        news_toolbar->addAction(more_news);
        window.addToolBar(Qt::BottomToolBarArea, news_toolbar);

        auto* instance_toolbar = new QToolBar(&window);
        auto* rename_button = new LabeledToolButton(instance_toolbar);
        rename_button->setText(
            u"Super Long Modpack Instance Name That Should Never Lock Main "
            "Window Minimum Width"_s);
        instance_toolbar->addWidget(rename_button);
        window.addToolBar(Qt::RightToolBarArea, instance_toolbar);

        auto* status_left = new QLabel(
            u"Minecraft 1.21.4, last played for 4h 12m 33s, total played for "
            "123h 45m 56s, has crashed."_s,
            &window);
        status_left->setSizePolicy(QSizePolicy::Ignored,
                                   QSizePolicy::Preferred);
        auto* status_center = new QLabel(u"Total playtime: 123h 45m"_s, &window);
        window.statusBar()->addPermanentWidget(status_left, 1);
        window.statusBar()->addPermanentWidget(status_center, 0);

        window.resize(900, 600);
        window.show();
        QCoreApplication::processEvents();

        QVERIFY2(
            window.minimumSizeHint().width() < 450,
            qPrintable(QString::number(window.minimumSizeHint().width())));
        QVERIFY2(news_label->width() > 500,
                 qPrintable(QString::number(news_label->width())));
    }

    void testWideBarAccessibility()
    {
        QAccessible::setActive(true);

        WideBar bar;
        bar.setObjectName(u"actionsToolbar"_s);

        QAction enable_action(u"&Enable"_s, &bar);
        enable_action.setObjectName(u"actionEnableItem"_s);
        QAction disable_action(u"&Disable"_s, &bar);
        disable_action.setObjectName(u"actionDisableItem"_s);

        bar.addAction(&enable_action);
        bar.addAction(&disable_action);

        auto* enable_btn = bar.findChild<QToolButton*>(u"actionEnableItem"_s);
        auto* disable_btn = bar.findChild<QToolButton*>(u"actionDisableItem"_s);
        QVERIFY(enable_btn != nullptr);
        QVERIFY(disable_btn != nullptr);
        QCOMPARE(enable_btn->focusPolicy(), Qt::TabFocus);
        QCOMPARE(disable_btn->focusPolicy(), Qt::TabFocus);

        // Trigger QAction::changed and verify focus policy stays Qt::TabFocus.
        enable_action.setEnabled(false);
        enable_action.setEnabled(true);
        QCOMPARE(enable_btn->focusPolicy(), Qt::TabFocus);

        QAccessibleInterface* enable_iface =
            QAccessible::queryAccessibleInterface(enable_btn);
        QVERIFY(enable_iface != nullptr);
        QCOMPARE(enable_iface->text(QAccessible::Name), u"Enable"_s);
        QVERIFY(enable_iface->state().focusable);
    }

    void testFormsAccessibility()
    {
        QAccessible::setActive(true);

        // StoragePage must not contain disabled empty spacer buttons.
        StoragePage storage_page(nullptr);
        const auto storage_buttons =
            storage_page.findChildren<QAbstractButton*>();
        QVERIFY(!storage_buttons.isEmpty());
        for (QAbstractButton* button : storage_buttons)
        {
            QAccessibleInterface* iface =
                QAccessible::queryAccessibleInterface(button);
            QVERIFY(iface != nullptr);
            QVERIFY2(!iface->text(QAccessible::Name).trimmed().isEmpty(),
                     qPrintable(button->objectName()));
        }

        // CustomCommands must expose buddy labels and logical visual tab order.
        CustomCommands commands;
        commands.initialize(true, true, QString(), QString(), QString());
        auto* pre_edit = commands.findChild<QLineEdit*>(u"preLaunchCmdTextBox"_s);
        auto* wrapper_edit =
            commands.findChild<QLineEdit*>(u"wrapperCmdTextBox"_s);
        auto* post_edit = commands.findChild<QLineEdit*>(u"postExitCmdTextBox"_s);
        QVERIFY(pre_edit != nullptr);
        QVERIFY(wrapper_edit != nullptr);
        QVERIFY(post_edit != nullptr);
        QCOMPARE(nextTabStop(pre_edit), wrapper_edit);
        QCOMPARE(nextTabStop(wrapper_edit), post_edit);

        QAccessibleInterface* pre_iface =
            QAccessible::queryAccessibleInterface(pre_edit);
        QVERIFY(pre_iface != nullptr);
        QVERIFY(!pre_iface->text(QAccessible::Name).isEmpty());
        QVERIFY(!pre_iface->relations(QAccessible::Label).isEmpty());

        // UntrustedModsDialog mod list must expose a non-empty accessible name.
        UntrustedModsDialog untrusted({u"example.jar"_s});
        auto* mod_list = untrusted.findChild<QListWidget*>(u"modList"_s);
        QVERIFY(mod_list != nullptr);
        QAccessibleInterface* mod_list_iface =
            QAccessible::queryAccessibleInterface(mod_list);
        QVERIFY(mod_list_iface != nullptr);
        QVERIFY(!mod_list_iface->text(QAccessible::Name).isEmpty());
    }

    void testDialogsAllowShrinking()
    {
        UntrustedModsDialog untrusted({u"example.jar"_s});
        untrusted.ensurePolished();
        auto* label_above = untrusted.findChild<QLabel*>(u"labelAbove"_s);
        auto* label_below = untrusted.findChild<QLabel*>(u"labelBelow"_s);
        QVERIFY(label_above != nullptr);
        QVERIFY(label_below != nullptr);
        QVERIFY(label_above->wordWrap());
        QVERIFY(label_below->wordWrap());
        QVERIFY2(label_below->minimumSizeHint().width() <
                     label_below->sizeHint().width(),
                 qPrintable(QString::number(
                     label_below->minimumSizeHint().width())));

        MSALoginDialog msa_dialog;
        msa_dialog.ensurePolished();
        QVERIFY(msa_dialog.layout() != nullptr);
        QVERIFY(msa_dialog.layout()->sizeConstraint() !=
                QLayout::SetFixedSize);
        QCOMPARE(msa_dialog.minimumWidth(), 0);
        QVERIFY2(msa_dialog.minimumSizeHint().width() < 420,
                 qPrintable(QString::number(
                     msa_dialog.minimumSizeHint().width())));

        ModrinthSourceDialog source_dialog(nullptr, {}, {});
        source_dialog.ensurePolished();
        QCOMPARE(source_dialog.minimumWidth(), 0);
        QVERIFY2(source_dialog.minimumSizeHint().width() < 520,
                 qPrintable(QString::number(
                     source_dialog.minimumSizeHint().width())));
        QVERIFY2(source_dialog.width() >= 520,
                 qPrintable(QString::number(source_dialog.width())));
    }
};

int main(int argc, char* argv[])
{
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
    {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QApplication app(argc, argv);
    AccessibilityTest tc;
    return QTest::qExec(&tc, argc, argv);
}

#include "Accessibility_test.moc"
