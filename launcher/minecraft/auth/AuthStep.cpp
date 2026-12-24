#include "AuthStep.h"

#include "AuthRequest.h"

AuthStep::AuthStep(AccountData* data) : QObject(nullptr), m_data(data)
{
}

AuthStep::~AuthStep() noexcept = default;

void AuthStep::abort()
{
    const auto requests = findChildren<AuthRequest*>(Qt::FindDirectChildrenOnly);
    for (AuthRequest* request : requests)
    {
        request->disconnect(this);
        request->abort();
        request->deleteLater();
    }
}

#include "moc_AuthStep.cpp"
