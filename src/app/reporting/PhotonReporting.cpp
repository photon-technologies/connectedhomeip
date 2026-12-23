//
// Created by Mark Ragaee on 25/08/2025.
//

#include <app/reporting/PhotonReporting.h>

namespace chip {
namespace app {
namespace PhotonReporting {

namespace {
Hooks sHooks;
} // namespace

void SetHooks(const Hooks & hooks)
{
    sHooks = hooks;
}

void NotifyAttributeChanged(const AttributePathParams & path)
{
    if (sHooks.attributeChanged != nullptr)
    {
        sHooks.attributeChanged(path);
    }
}

void NotifyEventLogged(const ConcreteEventPath & path, FabricIndex fabricIndex, PriorityLevel priority, EventNumber eventNumber,
                       const Timestamp & timestamp)
{
    if (sHooks.eventLogged != nullptr)
    {
        sHooks.eventLogged(path, fabricIndex, priority, eventNumber, timestamp);
    }
}

} // namespace PhotonReporting
} // namespace app
} // namespace chip

// The retired weak hooks, now strong no-ops: an application still defining them fails to link (multiple
// definition) instead of silently losing events. Register through chip::app::PhotonReporting::SetHooks.
void PhotonReportingAttributeChangeCallback(const chip::app::AttributePathParams &);
void PhotonReportingNewEventGenerated(chip::app::ConcreteEventPath &, uint8_t, uint8_t, uint64_t, uint8_t *, uint32_t);

void PhotonReportingAttributeChangeCallback(const chip::app::AttributePathParams &) {}
void PhotonReportingNewEventGenerated(chip::app::ConcreteEventPath &, uint8_t, uint8_t, uint64_t, uint8_t *, uint32_t) {}
