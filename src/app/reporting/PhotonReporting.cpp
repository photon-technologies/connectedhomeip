//
// Created by Mark Ragaee on 25/08/2025.
//

#include <app/reporting/PhotonReporting.h>

void  __attribute__((weak)) PhotonReportingAttributeChangeCallback(const chip::app::AttributePathParams & path) {}
void __attribute__((weak)) PhotonReportingNewEventGenerated(const chip::app::ConcreteEventPath & aPath, uint8_t fabricIndex,
                                                             uint8_t priority, chip::EventNumber eventNumber,
                                                             const chip::app::Timestamp & timestamp)
{}
