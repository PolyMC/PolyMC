#include "JavaSettingsWidget.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QSpinBox>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QToolButton>
#include <QFileDialog>
#include <QStyle>
#include <QFileInfo>
#include <QMessageBox>

#include <algorithm>
#include <limits>
#include <memory>
#include <utility>

#include "JavaCommon.h"
#include "java/JavaInstall.h"
#include "java/JavaInstallList.h"
#include "java/JavaUtils.h"
#include "FileSystem.h"

#include "ui/dialogs/CustomMessageBox.h"
#include "ui/widgets/VersionSelectWidget.h"

#include "Application.h"
#include "BuildConfig.h"
#include "settings/SettingsObject.h"

#include "SystemInformation.h"

using namespace Qt::StringLiterals;

namespace
{
constexpr int g_low_memory_warning_threshold_mib = 1024;
constexpr int g_fallback_max_memory_mib = 65536;
}  // namespace

JavaSettingsWidget::JavaSettingsWidget(QWidget* parent) : QWidget(parent)
{
    m_availableMemory = SystemInformation::getSystemMemoryInMiB();

    goodIcon = APPLICATION->getThemedIcon(u"status-good"_s);
    yellowIcon = APPLICATION->getThemedIcon(u"status-yellow"_s);
    badIcon = APPLICATION->getThemedIcon(u"status-bad"_s);
    setupUi();

    connect(m_minMemSpinBox, &QSpinBox::valueChanged, this,
            &JavaSettingsWidget::memoryValueChanged);
    connect(m_maxMemSpinBox, &QSpinBox::valueChanged, this,
            &JavaSettingsWidget::memoryValueChanged);
    connect(m_permGenSpinBox, &QSpinBox::valueChanged, this,
            &JavaSettingsWidget::memoryValueChanged);

    connect(m_minMemSpinBox, &QSpinBox::editingFinished, this,
            &JavaSettingsWidget::normalizeMemory);
    connect(m_maxMemSpinBox, &QSpinBox::editingFinished, this,
            &JavaSettingsWidget::normalizeMemory);

    connect(m_versionWidget, &VersionSelectWidget::selectedVersionChanged, this,
            &JavaSettingsWidget::javaVersionSelected);
    connect(m_javaBrowseBtn, &QPushButton::clicked, this,
            &JavaSettingsWidget::onJavaBrowseClicked);
    connect(m_javaPathTextBox, &QLineEdit::textEdited, this,
            &JavaSettingsWidget::javaPathEdited);
    connect(m_javaStatusBtn, &QToolButton::clicked, this,
            &JavaSettingsWidget::onJavaStatusClicked);
}

void JavaSettingsWidget::setupUi()
{
    setObjectName(QStringLiteral("javaSettingsWidget"));
    m_verticalLayout = new QVBoxLayout(this);
    m_verticalLayout->setObjectName(QStringLiteral("verticalLayout"));

    m_versionWidget = new VersionSelectWidget(this);
    m_verticalLayout->addWidget(m_versionWidget);

    m_horizontalLayout = new QHBoxLayout();
    m_horizontalLayout->setObjectName(QStringLiteral("horizontalLayout"));
    m_javaPathTextBox = new QLineEdit(this);
    m_javaPathTextBox->setObjectName(QStringLiteral("javaPathTextBox"));

    m_horizontalLayout->addWidget(m_javaPathTextBox);

    m_javaBrowseBtn = new QPushButton(this);
    m_javaBrowseBtn->setObjectName(QStringLiteral("javaBrowseBtn"));

    m_horizontalLayout->addWidget(m_javaBrowseBtn);

    m_javaStatusBtn = new QToolButton(this);
    m_javaStatusBtn->setIcon(yellowIcon);
    m_horizontalLayout->addWidget(m_javaStatusBtn);

    m_verticalLayout->addLayout(m_horizontalLayout);

    m_memoryGroupBox = new QGroupBox(this);
    m_memoryGroupBox->setObjectName(QStringLiteral("memoryGroupBox"));
    m_gridLayout_2 = new QGridLayout(m_memoryGroupBox);
    m_gridLayout_2->setObjectName(QStringLiteral("gridLayout_2"));

    const int max_spin_memory =
        (m_availableMemory == 0)
            ? g_fallback_max_memory_mib
            : static_cast<int>(qBound<uint64_t>(
                  64, m_availableMemory,
                  static_cast<uint64_t>(std::numeric_limits<int>::max())));

    m_labelMinMem = new QLabel(m_memoryGroupBox);
    m_labelMinMem->setObjectName(QStringLiteral("labelMinMem"));
    m_gridLayout_2->addWidget(m_labelMinMem, 0, 0, 1, 1);

    m_minMemSpinBox = new QSpinBox(m_memoryGroupBox);
    m_minMemSpinBox->setObjectName(QStringLiteral("minMemSpinBox"));
    m_minMemSpinBox->setSuffix(QStringLiteral(" MiB"));
    m_minMemSpinBox->setMinimum(1);
    m_minMemSpinBox->setMaximum(max_spin_memory);
    m_minMemSpinBox->setSingleStep(128);
    m_labelMinMem->setBuddy(m_minMemSpinBox);
    m_gridLayout_2->addWidget(m_minMemSpinBox, 0, 1, 1, 1);

    m_labelMaxMem = new QLabel(m_memoryGroupBox);
    m_labelMaxMem->setObjectName(QStringLiteral("labelMaxMem"));
    m_gridLayout_2->addWidget(m_labelMaxMem, 1, 0, 1, 1);

    m_maxMemSpinBox = new QSpinBox(m_memoryGroupBox);
    m_maxMemSpinBox->setObjectName(QStringLiteral("maxMemSpinBox"));
    m_maxMemSpinBox->setSuffix(QStringLiteral(" MiB"));
    m_maxMemSpinBox->setMinimum(8);
    m_maxMemSpinBox->setMaximum(max_spin_memory);
    m_maxMemSpinBox->setSingleStep(128);
    m_labelMaxMem->setBuddy(m_maxMemSpinBox);
    m_gridLayout_2->addWidget(m_maxMemSpinBox, 1, 1, 1, 1);

    m_lowMemWarnWidget = new QWidget(m_memoryGroupBox);
    m_lowMemWarnWidget->setVisible(false);
    m_lowMemWarnLayout = new QHBoxLayout(m_lowMemWarnWidget);
    m_lowMemWarnIcon = new QLabel(m_lowMemWarnWidget);
    // TODO(crueter): add warning theme icons.
    m_lowMemWarnIcon->setPixmap(
        style()
            ->standardIcon(QStyle::SP_MessageBoxWarning, nullptr, this)
            .pixmap(QSize(24, 24), devicePixelRatioF()));
    m_lowMemWarnLabel = new QLabel(m_lowMemWarnWidget);
    m_lowMemWarnLabel->setWordWrap(true);
    m_lowMemWarnLayout->addWidget(m_lowMemWarnIcon);
    m_lowMemWarnLayout->addWidget(m_lowMemWarnLabel, 1);
    m_gridLayout_2->addWidget(m_lowMemWarnWidget, 2, 0, 1, 2);

    m_labelPermGen = new QLabel(m_memoryGroupBox);
    m_labelPermGen->setObjectName(QStringLiteral("labelPermGen"));
    m_labelPermGen->setText(QStringLiteral("PermGen:"));
    m_gridLayout_2->addWidget(m_labelPermGen, 3, 0, 1, 1);
    m_labelPermGen->setVisible(false);

    m_permGenSpinBox = new QSpinBox(m_memoryGroupBox);
    m_permGenSpinBox->setObjectName(QStringLiteral("permGenSpinBox"));
    m_permGenSpinBox->setSuffix(QStringLiteral(" MiB"));
    m_permGenSpinBox->setMinimum(64);
    m_permGenSpinBox->setMaximum(max_spin_memory);
    m_permGenSpinBox->setSingleStep(8);
    m_gridLayout_2->addWidget(m_permGenSpinBox, 3, 1, 1, 1);
    m_permGenSpinBox->setVisible(false);

    m_verticalLayout->addWidget(m_memoryGroupBox);

    retranslate();
}

void JavaSettingsWidget::initialize()
{
    m_versionWidget->initialize(APPLICATION->javalist(), true);
    m_versionWidget->setResizeOn(2);
    const auto settings = APPLICATION->settings();
    // Memory
    observedMinMemory = settings->get(u"MinMemAlloc"_s).toInt();
    observedMaxMemory = settings->get(u"MaxMemAlloc"_s).toInt();
    observedPermGenMemory = settings->get(u"PermGen"_s).toInt();
    m_minMemSpinBox->setValue(observedMinMemory);
    m_maxMemSpinBox->setValue(observedMaxMemory);
    m_permGenSpinBox->setValue(observedPermGenMemory);

    m_lowMemWarnWidget->setVisible(m_maxMemSpinBox->value() <
                                   g_low_memory_warning_threshold_mib);
}

void JavaSettingsWidget::refresh()
{
    if (JavaUtils::getJavaCheckPath().isEmpty())
    {
        JavaCommon::javaCheckNotFound(this);
        return;
    }
    m_versionWidget->loadList();
}

JavaSettingsWidget::ValidationStatus JavaSettingsWidget::validate()
{
    switch (javaStatus)
    {
        default:
        case JavaStatus::NotSet:
        case JavaStatus::DoesNotExist:
        case JavaStatus::DoesNotStart:
        case JavaStatus::ReturnedInvalidData:
        {
            const int button =
                CustomMessageBox::selectable(
                    this, tr("No Java version selected"),
                    tr("You didn't select a Java version or selected something "
                       "that doesn't work.\n"
                       "%1 will not be able to start Minecraft.\n"
                       "Do you wish to proceed without any Java?"
                       "\n\n"
                       "You can change the Java version in the settings "
                       "later.\n")
                        .arg(QString::fromUtf8(BuildConfig.LAUNCHER_NAME)),
                    QMessageBox::Warning, QMessageBox::Yes | QMessageBox::No,
                    QMessageBox::NoButton)
                    ->exec();
            if (button != QMessageBox::Yes)
            {
                return ValidationStatus::Bad;
            }
            return ValidationStatus::JavaBad;
        }
        case JavaStatus::Pending:
        {
            return ValidationStatus::Bad;
        }
        case JavaStatus::Good:
        {
            return ValidationStatus::AllOK;
        }
    }
}

QString JavaSettingsWidget::javaPath() const
{
    return m_javaPathTextBox->text();
}

int JavaSettingsWidget::maxHeapSize() const
{
    return m_maxMemSpinBox->value();
}

int JavaSettingsWidget::minHeapSize() const
{
    return m_minMemSpinBox->value();
}

bool JavaSettingsWidget::permGenEnabled() const
{
    return m_permGenSpinBox->isVisible();
}

int JavaSettingsWidget::permGenSize() const
{
    return m_permGenSpinBox->value();
}

void JavaSettingsWidget::memoryValueChanged(int)
{
    bool actually_changed = false;
    const int min_memory = m_minMemSpinBox->value();
    const int max_memory = m_maxMemSpinBox->value();
    const int perm_gen = m_permGenSpinBox->value();
    const QObject* sender_object = sender();
    if (sender_object == m_minMemSpinBox && min_memory != observedMinMemory)
    {
        actually_changed = true;
    }
    else if (sender_object == m_maxMemSpinBox &&
             max_memory != observedMaxMemory)
    {
        actually_changed = true;
    }
    else if (sender_object == m_permGenSpinBox &&
             perm_gen != observedPermGenMemory)
    {
        actually_changed = true;
    }

    if (actually_changed)
    {
        checkJavaPathOnEdit(m_javaPathTextBox->text());
    }

    m_lowMemWarnWidget->setVisible(max_memory <
                                   g_low_memory_warning_threshold_mib);
}

void JavaSettingsWidget::normalizeMemory()
{
    const int min_memory = m_minMemSpinBox->value();
    const int max_memory = m_maxMemSpinBox->value();

    if (min_memory > max_memory)
    {
        m_maxMemSpinBox->setValue(min_memory);
    }
}

void JavaSettingsWidget::javaVersionSelected(BaseVersionPtr version)
{
    const auto java = std::static_pointer_cast<JavaInstall>(version);
    if (!java)
    {
        return;
    }
    const bool visible = java->id.requiresPermGen();
    m_labelPermGen->setVisible(visible);
    m_permGenSpinBox->setVisible(visible);
    m_javaPathTextBox->setText(java->path);
    checkJavaPath(java->path);
}

void JavaSettingsWidget::onJavaBrowseClicked()
{
    QString filter;
#if defined Q_OS_WIN32
    filter = u"Java (javaw.exe)"_s;
#else
    filter = u"Java (java)"_s;
#endif
    const QString raw_path = QFileDialog::getOpenFileName(
        this, tr("Find Java executable"), QString(), filter);
    if (raw_path.isEmpty())
    {
        return;
    }
    const QString cooked_path = FS::normalizePath(raw_path);
    m_javaPathTextBox->setText(cooked_path);
    checkJavaPath(cooked_path);
}

void JavaSettingsWidget::onJavaStatusClicked()
{
    QString text;
    bool failed = false;
    switch (javaStatus)
    {
        case JavaStatus::NotSet:
            checkJavaPath(m_javaPathTextBox->text());
            return;
        case JavaStatus::DoesNotExist:
            text += QObject::tr(
                "The specified file either doesn't exist or is not a proper "
                "executable.");
            failed = true;
            break;
        case JavaStatus::DoesNotStart:
        {
            text += QObject::tr(
                "The specified Java binary didn't start properly.<br />");
            QString html_error = m_result.errorLog.toHtmlEscaped();
            if (!html_error.isEmpty())
            {
                html_error.replace(u'\n', u"<br />"_s);
                text += u"<font color=\"red\">%1</font>"_s.arg(html_error);
            }
            failed = true;
            break;
        }
        case JavaStatus::ReturnedInvalidData:
        {
            text += QObject::tr(
                "The specified Java binary returned unexpected results:<br />");
            QString html_output = m_result.outLog.toHtmlEscaped();
            if (!html_output.isEmpty())
            {
                html_output.replace(u'\n', u"<br />"_s);
                text += u"<font color=\"red\">%1</font>"_s.arg(html_output);
            }
            failed = true;
            break;
        }
        case JavaStatus::Good:
            text += QObject::tr(
                        "Java test succeeded!<br />Platform reported: %1<br "
                        "/>Java version "
                        "reported: %2<br />")
                        .arg(m_result.realPlatform.toHtmlEscaped(),
                             m_result.javaVersion.toString().toHtmlEscaped());
            break;
        case JavaStatus::Pending:
            // TODO: abort here?
            return;
    }
    CustomMessageBox::selectable(
        this,
        failed ? QObject::tr("Java test failure")
               : QObject::tr("Java test success"),
        text, failed ? QMessageBox::Critical : QMessageBox::Information)
        ->show();
}

void JavaSettingsWidget::setJavaStatus(JavaSettingsWidget::JavaStatus status)
{
    javaStatus = status;
    switch (javaStatus)
    {
        case JavaStatus::Good:
            m_javaStatusBtn->setIcon(goodIcon);
            break;
        case JavaStatus::NotSet:
        case JavaStatus::Pending:
            m_javaStatusBtn->setIcon(yellowIcon);
            break;
        default:
            m_javaStatusBtn->setIcon(badIcon);
            break;
    }
}

void JavaSettingsWidget::javaPathEdited(const QString& path)
{
    checkJavaPathOnEdit(path);
}

void JavaSettingsWidget::checkJavaPathOnEdit(const QString& path)
{
    const QString real_path = FS::resolveExecutable(path);
    const QFileInfo path_info(real_path);
    if (path_info.baseName().contains("java"_L1, Qt::CaseInsensitive))
    {
        checkJavaPath(path);
    }
    else if (!m_checker)
    {
        setJavaStatus(JavaStatus::NotSet);
    }
}

void JavaSettingsWidget::checkJavaPath(const QString& path)
{
    if (m_checker)
    {
        queuedCheck = path;
        return;
    }
    const QString real_path = FS::resolveExecutable(path);
    if (real_path.isNull())
    {
        setJavaStatus(JavaStatus::DoesNotExist);
        return;
    }
    setJavaStatus(JavaStatus::Pending);
    m_checker.reset(new JavaChecker());
    m_checker->m_path = path;
    m_checker->m_minMem = m_minMemSpinBox->value();
    m_checker->m_maxMem = m_maxMemSpinBox->value();
    if (m_permGenSpinBox->isVisible())
    {
        m_checker->m_permGen = m_permGenSpinBox->value();
    }
    connect(m_checker.get(), &JavaChecker::checkFinished, this,
            &JavaSettingsWidget::checkFinished);
    m_checker->performCheck();
}

void JavaSettingsWidget::checkFinished(const JavaCheckResult& result)
{
    m_result = result;
    switch (result.validity)
    {
        case JavaCheckResult::Validity::Valid:
        {
            setJavaStatus(JavaStatus::Good);
            break;
        }
        case JavaCheckResult::Validity::ReturnedInvalidData:
        {
            setJavaStatus(JavaStatus::ReturnedInvalidData);
            break;
        }
        case JavaCheckResult::Validity::Errored:
        {
            setJavaStatus(JavaStatus::DoesNotStart);
            break;
        }
    }
    m_checker.reset();
    if (!queuedCheck.isNull())
    {
        const QString next_check = std::exchange(queuedCheck, QString());
        checkJavaPath(next_check);
    }
}

void JavaSettingsWidget::retranslate()
{
    m_memoryGroupBox->setTitle(tr("Memory"));
    m_maxMemSpinBox->setToolTip(
        tr("The maximum amount of memory Minecraft is allowed to use."));
    m_labelMinMem->setText(tr("Minimum memory allocation:"));
    m_labelMaxMem->setText(tr("Maximum memory allocation:"));
    m_lowMemWarnLabel->setText(
        tr("Allocating less than 1024 MiB may cause performance issues on "
           "newer versions! Use with caution."));
    m_minMemSpinBox->setToolTip(
        tr("The amount of memory Minecraft is started with."));
    m_permGenSpinBox->setToolTip(
        tr("The amount of memory available to store loaded Java classes."));
    m_javaBrowseBtn->setText(tr("Browse"));
}

#include "moc_JavaSettingsWidget.cpp"
