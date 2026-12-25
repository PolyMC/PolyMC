#include "AuthStep.h"

#include "AuthRequest.h"

#include <utility>

AuthStep::AuthStep(AccountDataPtr data)
    : QObject(nullptr), m_data(std::move(data))
{
}

AuthStep::~AuthStep() noexcept = default;

void AuthStep::abort()
{
    const auto requests =
        findChildren<AuthRequest*>(Qt::FindDirectChildrenOnly);
    for (AuthRequest* request : requests)
    {
        request->disconnect(this);
        request->abort();
        request->deleteLater();
    }
}

#include "moc_AuthStep.cpp"
