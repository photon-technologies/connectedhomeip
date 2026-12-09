//
// Created by Mark Ragaee on 25/08/2025.
//
#pragma once

#include <app/AttributePathParams.h>
#include <app/ConcreteEventPath.h>
#include <app/EventLoggingTypes.h>
#include <lib/core/DataModelTypes.h>

namespace chip {
namespace app {
namespace PhotonReporting {

// An attribute was marked dirty (Engine::SetDirty).
using AttributeChangedHook = void (*)(const AttributePathParams & path);

// An event was logged, under this event number and timestamp.
using EventLoggedHook = void (*)(const ConcreteEventPath & path, FabricIndex fabricIndex, PriorityLevel priority,
                                 EventNumber eventNumber, const Timestamp & timestamp);

struct Hooks
{
    AttributeChangedHook attributeChanged = nullptr;
    EventLoggedHook eventLogged           = nullptr;
};

// Register before the stack starts. Passing the hooks by type makes a signature drift a compile error.
void SetHooks(const Hooks & hooks);

void NotifyAttributeChanged(const AttributePathParams & path);
void NotifyEventLogged(const ConcreteEventPath & path, FabricIndex fabricIndex, PriorityLevel priority, EventNumber eventNumber,
                       const Timestamp & timestamp);

} // namespace PhotonReporting
} // namespace app
} // namespace chip
