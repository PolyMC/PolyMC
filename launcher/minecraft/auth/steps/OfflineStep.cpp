#include "OfflineStep.h"

#include <utility>

OfflineStep::OfflineStep(AccountDataPtr data) : AuthStep(std::move(data))
{
}
OfflineStep::~OfflineStep() noexcept = default;

QString OfflineStep::describe()
{
    return tr("Creating offline account.");
}

void OfflineStep::perform()
{
    Q_EMIT finished(AccountTaskState::STATE_WORKING,
                  tr("Created offline account."));
}

#include "moc_OfflineStep.cpp"
