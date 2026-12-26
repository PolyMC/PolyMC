#pragma once
#include <QWidget>

#include <java/JavaChecker.h>
#include <BaseVersion.h>
#include <QObjectPtr.h>
#include <QIcon>
#include <QString>

#include <cstdint>

class QLineEdit;
class VersionSelectWidget;
class QSpinBox;
class QPushButton;
class QVBoxLayout;
class QHBoxLayout;
class QGroupBox;
class QGridLayout;
class QLabel;
class QToolButton;

/**
 * This is a widget for all the Java settings dialogs and pages.
 */
class JavaSettingsWidget : public QWidget
{
    Q_OBJECT

public:
    explicit JavaSettingsWidget(QWidget* parent);
    virtual ~JavaSettingsWidget() {};

    enum class JavaStatus
    {
        NotSet,
        Pending,
        Good,
        DoesNotExist,
        DoesNotStart,
        ReturnedInvalidData
    } javaStatus = JavaStatus::NotSet;

    enum class ValidationStatus
    {
        Bad,
        JavaBad,
        AllOK
    };

    void refresh();
    void initialize();
    ValidationStatus validate();
    void retranslate();

    bool permGenEnabled() const;
    int permGenSize() const;
    int minHeapSize() const;
    int maxHeapSize() const;
    QString javaPath() const;

protected Q_SLOTS:
    void memoryValueChanged(int);
    void normalizeMemory();

    void javaPathEdited(const QString& path);
    void javaVersionSelected(BaseVersionPtr version);
    void on_javaBrowseBtn_clicked();
    void on_javaStatusBtn_clicked();
    void checkFinished(const JavaCheckResult& result);

protected: /* methods */
    void checkJavaPathOnEdit(const QString& path);
    void checkJavaPath(const QString& path);
    void setJavaStatus(JavaStatus status);
    void setupUi();

private: /* data */
    VersionSelectWidget* m_versionWidget = nullptr;
    QVBoxLayout* m_verticalLayout = nullptr;

    QLineEdit* m_javaPathTextBox = nullptr;
    QPushButton* m_javaBrowseBtn = nullptr;
    QToolButton* m_javaStatusBtn = nullptr;
    QHBoxLayout* m_horizontalLayout = nullptr;

    QGroupBox* m_memoryGroupBox = nullptr;
    QGridLayout* m_gridLayout_2 = nullptr;
    QSpinBox* m_maxMemSpinBox = nullptr;
    QLabel* m_labelMinMem = nullptr;
    QLabel* m_labelMaxMem = nullptr;
    QSpinBox* m_minMemSpinBox = nullptr;
    QLabel* m_labelPermGen = nullptr;
    QSpinBox* m_permGenSpinBox = nullptr;
    QIcon goodIcon;
    QIcon yellowIcon;
    QIcon badIcon;

    QWidget* m_lowMemWarnWidget = nullptr;
    QHBoxLayout* m_lowMemWarnLayout = nullptr;
    QLabel* m_lowMemWarnIcon = nullptr;
    QLabel* m_lowMemWarnLabel = nullptr;

    int observedMinMemory = 0;
    int observedMaxMemory = 0;
    int observedPermGenMemory = 0;
    QString queuedCheck;
    uint64_t m_availableMemory = 0ull;
    unique_qobject_ptr<JavaChecker> m_checker;
    JavaCheckResult m_result;
};
