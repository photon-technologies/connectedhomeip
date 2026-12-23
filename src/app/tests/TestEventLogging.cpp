/*
 *
 *    Copyright (c) 2021 Project CHIP Authors
 *    All rights reserved.
 *
 *    Licensed under the Apache License, Version 2.0 (the "License");
 *    you may not use this file except in compliance with the License.
 *    You may obtain a copy of the License at
 *
 *        http://www.apache.org/licenses/LICENSE-2.0
 *
 *    Unless required by applicable law or agreed to in writing, software
 *    distributed under the License is distributed on an "AS IS" BASIS,
 *    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *    See the License for the specific language governing permissions and
 *    limitations under the License.
 */

#include <access/SubjectDescriptor.h>
#include <app/EventHeader.h>
#include <app/EventLoggingDelegate.h>
#include <app/EventLoggingTypes.h>
#include <app/EventManagement.h>
#include <app/InteractionModelEngine.h>
#include <app/MessageDef/EventDataIB.h>
#include <app/MessageDef/EventReportIB.h>
#include <app/reporting/PhotonReporting.h>
#include <app/tests/AppTestContext.h>
#include <data-model-providers/codegen/Instance.h>
#include <lib/core/CHIPCore.h>
#include <lib/core/ErrorStr.h>
#include <lib/core/TLV.h>
#include <lib/core/TLVDebug.h>
#include <lib/core/TLVUtilities.h>
#include <lib/support/CHIPCounter.h>
#include <lib/support/CodeUtils.h>
#include <lib/support/EnforceFormat.h>
#include <lib/support/LinkedList.h>
#include <lib/support/logging/Constants.h>
#include <lib/support/tests/ExtraPwTestMacros.h>
#include <messaging/ExchangeContext.h>
#include <messaging/Flags.h>
#include <platform/CHIPDeviceLayer.h>
#include <system/SystemClock.h>
#include <system/TLVPacketBufferBackingStore.h>

#include <lib/core/StringBuilderAdapters.h>
#include <pw_unit_test/framework.h>

namespace {

static const chip::ClusterId kLivenessClusterId   = 0x00000022;
static const uint32_t kLivenessChangeEvent        = 1;
static const chip::EndpointId kTestEndpointId1    = 2;
static const chip::EndpointId kTestEndpointId2    = 3;
static const chip::TLV::Tag kLivenessDeviceStatus = chip::TLV::ContextTag(1);

static uint8_t gDebugEventBuffer[120];
static uint8_t gInfoEventBuffer[120];
static uint8_t gCritEventBuffer[120];
static chip::app::CircularEventBuffer gCircularEventBuffer[3];

class TestEventLogging : public chip::Testing::AppContext
{
public:
    // Performs setup for each individual test in the test suite
    void SetUp() override
    {
        const chip::app::LogStorageResources logStorageResources[] = {
            { &gDebugEventBuffer[0], sizeof(gDebugEventBuffer), chip::app::PriorityLevel::Debug },
            { &gInfoEventBuffer[0], sizeof(gInfoEventBuffer), chip::app::PriorityLevel::Info },
            { &gCritEventBuffer[0], sizeof(gCritEventBuffer), chip::app::PriorityLevel::Critical },
        };

        AppContext::SetUp();
        chip::app::InteractionModelEngine::GetInstance()->SetDataModelProvider(
            chip::app::CodegenDataModelProviderInstance(nullptr));
        ASSERT_EQ(mEventCounter.Init(0), CHIP_NO_ERROR);
        chip::app::EventManagement::CreateEventManagement(&GetExchangeManager(), MATTER_ARRAY_SIZE(logStorageResources),
                                                          gCircularEventBuffer, logStorageResources, &mEventCounter);
    }

    // Performs teardown for each individual test in the test suite
    void TearDown() override
    {
        chip::app::EventManagement::DestroyEventManagement();
        AppContext::TearDown();
    }

private:
    chip::MonotonicallyIncreasingCounter<chip::EventNumber> mEventCounter;
};

void ENFORCE_FORMAT(1, 2) SimpleDumpWriter(const char * aFormat, ...)
{
    va_list args;

    va_start(args, aFormat);

    vprintf(aFormat, args);

    va_end(args);
}

void PrintEventLog()
{
    chip::TLV::TLVReader reader;
    chip::app::CircularEventBufferWrapper bufWrapper;
    EXPECT_SUCCESS(
        chip::app::EventManagement::GetInstance().GetEventReader(reader, chip::app::PriorityLevel::Critical, &bufWrapper));
    EXPECT_SUCCESS(chip::TLV::Debug::Dump(reader, SimpleDumpWriter));
}

static void CheckLogState(chip::app::EventManagement & aLogMgmt, size_t expectedNumEvents, chip::app::PriorityLevel aPriority)
{
    chip::TLV::TLVReader reader;
    size_t elementCount;
    chip::app::CircularEventBufferWrapper bufWrapper;
    EXPECT_EQ(aLogMgmt.GetEventReader(reader, aPriority, &bufWrapper), CHIP_NO_ERROR);

    EXPECT_EQ(chip::TLV::Utilities::Count(reader, elementCount, false), CHIP_NO_ERROR);

    EXPECT_EQ(elementCount, expectedNumEvents);
    printf("elementCount vs expectedNumEvents : %u vs %u \n", static_cast<unsigned int>(elementCount),
           static_cast<unsigned int>(expectedNumEvents));
}

static void CheckLogReadOut(chip::app::EventManagement & alogMgmt, chip::EventNumber startingEventNumber, size_t expectedNumEvents,
                            chip::SingleLinkedListNode<chip::app::EventPathParams> * clusterInfo)
{
    CHIP_ERROR err;
    chip::TLV::TLVReader reader;
    chip::TLV::TLVWriter writer;
    size_t eventCount = 0;

    chip::Platform::ScopedMemoryBuffer<uint8_t> backingStore;
    VerifyOrDie(backingStore.Alloc(1024));

    size_t totalNumElements;
    writer.Init(backingStore.Get(), 1024);
    err = alogMgmt.FetchEventsSince(writer, clusterInfo, startingEventNumber, eventCount, chip::Access::SubjectDescriptor{});
    EXPECT_TRUE(err == CHIP_NO_ERROR || err == CHIP_END_OF_TLV);

    auto eventTLVSize = writer.GetLengthWritten() / eventCount;
    // XXX: Make sure that the sizes of our event storages are big enough to hold at least 3 events
    //      but small enough not to hold 4 events. It is very important to check this because of the
    //      hard-coded logic of this unit test.
    //      The size of TLV-encoded event can vary depending on the UTC vs system time controlled by
    //      the CHIP_DEVICE_CONFIG_EVENT_LOGGING_UTC_TIMESTAMPS, because the relative system time
    //      will be most likely encoded in 1 byte, while the UTC time will be encoded in 8 bytes.
    EXPECT_GE(sizeof(gDebugEventBuffer), eventTLVSize * 3);
    EXPECT_LT(sizeof(gDebugEventBuffer), eventTLVSize * 4);

    reader.Init(backingStore.Get(), writer.GetLengthWritten());

    EXPECT_EQ(chip::TLV::Utilities::Count(reader, totalNumElements, false), CHIP_NO_ERROR);

    printf("totalNumElements vs expectedNumEvents vs eventCount : %u vs %u vs %u \n", static_cast<unsigned int>(totalNumElements),
           static_cast<unsigned int>(expectedNumEvents), static_cast<unsigned int>(eventCount));
    EXPECT_EQ(totalNumElements, expectedNumEvents);
    EXPECT_EQ(totalNumElements, eventCount);
    reader.Init(backingStore.Get(), writer.GetLengthWritten());
    EXPECT_SUCCESS(chip::TLV::Debug::Dump(reader, SimpleDumpWriter));
}

class TestEventGenerator : public chip::app::EventLoggingDelegate
{
public:
    CHIP_ERROR WriteEvent(chip::TLV::TLVWriter & aWriter)
    {
        chip::TLV::TLVType dataContainerType;
        ReturnErrorOnFailure(aWriter.StartContainer(chip::TLV::ContextTag(chip::to_underlying(chip::app::EventDataIB::Tag::kData)),
                                                    chip::TLV::kTLVType_Structure, dataContainerType));
        ReturnErrorOnFailure(aWriter.Put(kLivenessDeviceStatus, mStatus));
        return aWriter.EndContainer(dataContainerType);
    }

    void SetStatus(int32_t aStatus) { mStatus = aStatus; }

private:
    int32_t mStatus;
};

TEST_F(TestEventLogging, TestCheckLogEventWithEvictToNextBuffer)
{

    chip::EventNumber eid1, eid2, eid3, eid4, eid5, eid6;
    chip::app::EventOptions options1;
    chip::app::EventOptions options2;
    TestEventGenerator testEventGenerator;

    options1.mPath                       = { kTestEndpointId1, kLivenessClusterId, kLivenessChangeEvent };
    options1.mPriority                   = chip::app::PriorityLevel::Info;
    options2.mPath                       = { kTestEndpointId2, kLivenessClusterId, kLivenessChangeEvent };
    options2.mPriority                   = chip::app::PriorityLevel::Info;
    chip::app::EventManagement & logMgmt = chip::app::EventManagement::GetInstance();
    testEventGenerator.SetStatus(0);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options1, eid1), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 1, chip::app::PriorityLevel::Debug);
    testEventGenerator.SetStatus(1);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options1, eid2), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 2, chip::app::PriorityLevel::Debug);
    testEventGenerator.SetStatus(0);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options1, eid3), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 3, chip::app::PriorityLevel::Debug);
    // Start to copy info event to next buffer since current debug buffer is full and info event is higher priority
    testEventGenerator.SetStatus(1);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options2, eid4), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 4, chip::app::PriorityLevel::Info);

    testEventGenerator.SetStatus(0);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options2, eid5), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 5, chip::app::PriorityLevel::Info);

    testEventGenerator.SetStatus(1);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options2, eid6), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 6, chip::app::PriorityLevel::Info);

    PrintEventLog();

    EXPECT_EQ((eid1 + 1), eid2);
    EXPECT_EQ((eid2 + 1), eid3);
    EXPECT_EQ((eid3 + 1), eid4);
    EXPECT_EQ((eid4 + 1), eid5);
    EXPECT_EQ((eid5 + 1), eid6);

    chip::SingleLinkedListNode<chip::app::EventPathParams> paths[2];

    paths[0].mValue.mEndpointId = kTestEndpointId1;
    paths[0].mValue.mClusterId  = kLivenessClusterId;

    paths[1].mValue.mEndpointId = kTestEndpointId2;
    paths[1].mValue.mClusterId  = kLivenessClusterId;
    paths[1].mValue.mEventId    = kLivenessChangeEvent;

    // interested paths are path list, expect to retrieve all events for each particular interested path
    CheckLogReadOut(logMgmt, 0, 3, &paths[0]);
    CheckLogReadOut(logMgmt, 1, 2, &paths[0]);
    CheckLogReadOut(logMgmt, 2, 1, &paths[0]);
    CheckLogReadOut(logMgmt, 3, 3, &paths[1]);
    CheckLogReadOut(logMgmt, 4, 2, &paths[1]);
    CheckLogReadOut(logMgmt, 5, 1, &paths[1]);

    paths[0].mpNext = &paths[1];
    // interested paths are path list, expect to retrieve all events for those interested paths
    CheckLogReadOut(logMgmt, 0, 6, paths);

    chip::SingleLinkedListNode<chip::app::EventPathParams> pathsWithWildcard[2];
    paths[0].mValue.mEndpointId = kTestEndpointId1;
    paths[0].mValue.mClusterId  = kLivenessClusterId;

    // second path is wildcard path at default, expect to retrieve all events
    CheckLogReadOut(logMgmt, 0, 6, &pathsWithWildcard[1]);

    paths[0].mpNext = &paths[1];
    // first path is not wildcard, second path is wildcard path at default, expect to retrieve all events
    CheckLogReadOut(logMgmt, 0, 6, pathsWithWildcard);
}

TEST_F(TestEventLogging, TestCheckLogEventWithDiscardLowEvent)
{

    chip::EventNumber eid1, eid2, eid3, eid4, eid5, eid6;
    chip::app::EventOptions options;
    options.mPath     = { kTestEndpointId1, kLivenessClusterId, kLivenessChangeEvent };
    options.mPriority = chip::app::PriorityLevel::Debug;
    TestEventGenerator testEventGenerator;

    chip::app::EventManagement & logMgmt = chip::app::EventManagement::GetInstance();
    testEventGenerator.SetStatus(0);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options, eid1), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 1, chip::app::PriorityLevel::Debug);
    testEventGenerator.SetStatus(1);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options, eid2), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 2, chip::app::PriorityLevel::Debug);
    testEventGenerator.SetStatus(0);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options, eid3), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 3, chip::app::PriorityLevel::Debug);
    CheckLogState(logMgmt, 3, chip::app::PriorityLevel::Info);
    // Start to drop off debug event since debug event can only be saved in debug buffer
    testEventGenerator.SetStatus(1);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options, eid4), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 3, chip::app::PriorityLevel::Debug);
    CheckLogState(logMgmt, 3, chip::app::PriorityLevel::Info);

    testEventGenerator.SetStatus(0);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options, eid5), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 3, chip::app::PriorityLevel::Debug);
    CheckLogState(logMgmt, 3, chip::app::PriorityLevel::Info);

    testEventGenerator.SetStatus(1);
    EXPECT_EQ(logMgmt.LogEvent(&testEventGenerator, options, eid6), CHIP_NO_ERROR);
    CheckLogState(logMgmt, 3, chip::app::PriorityLevel::Debug);
}

class SyncableClock : public chip::System::Clock::Internal::MockClock
{
public:
    CHIP_ERROR GetClock_RealTime(chip::System::Clock::Microseconds64 & aCurTime) override
    {
        VerifyOrReturnError(mRealTimeSynced, CHIP_ERROR_REAL_TIME_NOT_SYNCED);
        return MockClock::GetClock_RealTime(aCurTime);
    }

    CHIP_ERROR GetClock_RealTimeMS(chip::System::Clock::Milliseconds64 & aCurTime) override
    {
        VerifyOrReturnError(mRealTimeSynced, CHIP_ERROR_REAL_TIME_NOT_SYNCED);
        return MockClock::GetClock_RealTimeMS(aCurTime);
    }

    void Sync(chip::System::Clock::Milliseconds64 aRealTime)
    {
        EXPECT_EQ(SetClock_RealTime(aRealTime), CHIP_NO_ERROR);
        mRealTimeSynced = true;
    }

    void Unsync() { mRealTimeSynced = false; }

    void Advance(chip::System::Clock::Milliseconds64 aIncrement)
    {
        AdvanceMonotonic(aIncrement);
        AdvanceRealTime(aIncrement);
    }

private:
    bool mRealTimeSynced = false;
};

constexpr chip::System::Clock::Milliseconds64 kStartupMonotonicTime(5000);
constexpr chip::System::Clock::Milliseconds64 kSyncedEpochTime(1765000000000);

class TestEventLoggingClockSync : public TestEventLogging
{
public:
    void SetUp() override
    {
        mRealClock = &chip::System::SystemClock();
        mClock.SetMonotonic(kStartupMonotonicTime);
        chip::System::Clock::Internal::SetSystemClockForTesting(&mClock);
        TestEventLogging::SetUp();
    }

    void TearDown() override
    {
        TestEventLogging::TearDown();
        chip::System::Clock::Internal::SetSystemClockForTesting(mRealClock);
    }

protected:
    SyncableClock mClock;

private:
    chip::System::Clock::ClockBase * mRealClock = nullptr;
};

void LogLivenessEvent(chip::app::EventManagement & aLogMgmt)
{
    TestEventGenerator testEventGenerator;
    testEventGenerator.SetStatus(0);
    chip::app::EventOptions options;
    options.mPath     = { kTestEndpointId1, kLivenessClusterId, kLivenessChangeEvent };
    options.mPriority = chip::app::PriorityLevel::Info;
    chip::EventNumber eventNumber;
    EXPECT_EQ(aLogMgmt.LogEvent(&testEventGenerator, options, eventNumber), CHIP_NO_ERROR);
}

struct ReportedEventTime
{
    chip::app::Timestamp mTimestamp;
    bool mDeltaEncoded = false;
};

size_t FetchEventTimes(chip::app::EventManagement & aLogMgmt, chip::Span<ReportedEventTime> aEventTimes)
{
    uint8_t backingStore[512];
    chip::TLV::TLVWriter writer;
    writer.Init(backingStore);
    chip::SingleLinkedListNode<chip::app::EventPathParams> wildcardPath;
    chip::EventNumber startingEventNumber = 0;
    size_t eventCount                     = 0;
    CHIP_ERROR err =
        aLogMgmt.FetchEventsSince(writer, &wildcardPath, startingEventNumber, eventCount, chip::Access::SubjectDescriptor{});
    EXPECT_TRUE(err == CHIP_NO_ERROR || err == CHIP_END_OF_TLV);

    chip::TLV::TLVReader reader;
    reader.Init(backingStore, writer.GetLengthWritten());
    chip::app::EventHeader header;
    size_t decodedCount = 0;
    while ((decodedCount < aEventTimes.size()) && (reader.Next() == CHIP_NO_ERROR))
    {
        chip::app::EventReportIB::Parser report;
        chip::app::EventDataIB::Parser data;
        EXPECT_EQ(report.Init(reader), CHIP_NO_ERROR);
        EXPECT_EQ(report.GetEventData(&data), CHIP_NO_ERROR);
        EXPECT_EQ(data.DecodeEventHeader(header), CHIP_NO_ERROR);
        uint64_t delta;
        aEventTimes[decodedCount].mTimestamp = header.mTimestamp;
        aEventTimes[decodedCount].mDeltaEncoded =
            (data.GetDeltaEpochTimestamp(&delta) == CHIP_NO_ERROR) || (data.GetDeltaSystemTimestamp(&delta) == CHIP_NO_ERROR);
        decodedCount++;
    }
    EXPECT_EQ(decodedCount, eventCount);
    return decodedCount;
}

TEST_F(TestEventLoggingClockSync, SystemEventIsReportedAsEpochOnceClockIsSynced)
{
    chip::app::EventManagement & logMgmt = chip::app::EventManagement::GetInstance();
    mClock.Advance(chip::System::Clock::Milliseconds64(1500));
    LogLivenessEvent(logMgmt);

    mClock.Advance(chip::System::Clock::Milliseconds64(2000));
    mClock.Sync(kSyncedEpochTime);

    ReportedEventTime eventTimes[1];
    ASSERT_EQ(FetchEventTimes(logMgmt, chip::Span<ReportedEventTime>(eventTimes)), 1u);
    EXPECT_TRUE(eventTimes[0].mTimestamp.IsEpoch());
    EXPECT_EQ(eventTimes[0].mTimestamp.mValue, kSyncedEpochTime.count() - 2000);

    mClock.Unsync();
    ASSERT_EQ(FetchEventTimes(logMgmt, chip::Span<ReportedEventTime>(eventTimes)), 1u);
    EXPECT_TRUE(eventTimes[0].mTimestamp.IsEpoch());
    EXPECT_EQ(eventTimes[0].mTimestamp.mValue, kSyncedEpochTime.count() - 2000);
}

TEST_F(TestEventLoggingClockSync, EventsFromBeforeAndAfterSyncAreReportedAsAbsoluteEpoch)
{
    chip::app::EventManagement & logMgmt = chip::app::EventManagement::GetInstance();
    mClock.Advance(chip::System::Clock::Milliseconds64(1000));
    LogLivenessEvent(logMgmt);
    mClock.Advance(chip::System::Clock::Milliseconds64(1000));
    LogLivenessEvent(logMgmt);

    mClock.Advance(chip::System::Clock::Milliseconds64(1000));
    mClock.Sync(kSyncedEpochTime);
    LogLivenessEvent(logMgmt);
    mClock.Advance(chip::System::Clock::Milliseconds64(1000));
    LogLivenessEvent(logMgmt);

    ReportedEventTime eventTimes[4];
    ASSERT_EQ(FetchEventTimes(logMgmt, chip::Span<ReportedEventTime>(eventTimes)), 4u);
    const uint64_t expected[] = { kSyncedEpochTime.count() - 2000, kSyncedEpochTime.count() - 1000, kSyncedEpochTime.count(),
                                  kSyncedEpochTime.count() + 1000 };
    for (size_t i = 0; i < 4; i++)
    {
        EXPECT_TRUE(eventTimes[i].mTimestamp.IsEpoch());
        EXPECT_EQ(eventTimes[i].mTimestamp.mValue, expected[i]);
        EXPECT_FALSE(eventTimes[i].mDeltaEncoded);
    }
}

TEST_F(TestEventLoggingClockSync, SystemEventsAreDeltaEncodedWhileClockIsNotSynced)
{
    chip::app::EventManagement & logMgmt = chip::app::EventManagement::GetInstance();
    mClock.Advance(chip::System::Clock::Milliseconds64(1000));
    LogLivenessEvent(logMgmt);
    mClock.Advance(chip::System::Clock::Milliseconds64(1000));
    LogLivenessEvent(logMgmt);

    ReportedEventTime eventTimes[2];
    ASSERT_EQ(FetchEventTimes(logMgmt, chip::Span<ReportedEventTime>(eventTimes)), 2u);
    EXPECT_TRUE(eventTimes[0].mTimestamp.IsSystem());
    EXPECT_EQ(eventTimes[0].mTimestamp.mValue, 1000u);
    EXPECT_FALSE(eventTimes[0].mDeltaEncoded);
    EXPECT_TRUE(eventTimes[1].mTimestamp.IsSystem());
    EXPECT_EQ(eventTimes[1].mTimestamp.mValue, 2000u);
    EXPECT_TRUE(eventTimes[1].mDeltaEncoded);
}

TEST_F(TestEventLoggingClockSync, ConvertedTimeIsStableAcrossReadsAfterAClockCorrection)
{
    chip::app::EventManagement & logMgmt = chip::app::EventManagement::GetInstance();
    mClock.Advance(chip::System::Clock::Milliseconds64(1500));
    LogLivenessEvent(logMgmt);

    mClock.Advance(chip::System::Clock::Milliseconds64(2000));
    mClock.Sync(kSyncedEpochTime);

    ReportedEventTime eventTimes[1];
    ASSERT_EQ(FetchEventTimes(logMgmt, chip::Span<ReportedEventTime>(eventTimes)), 1u);
    EXPECT_TRUE(eventTimes[0].mTimestamp.IsEpoch());
    EXPECT_EQ(eventTimes[0].mTimestamp.mValue, kSyncedEpochTime.count() - 2000);

    mClock.Advance(chip::System::Clock::Milliseconds64(60000));
    mClock.Sync(kSyncedEpochTime + chip::System::Clock::Milliseconds64(60000 + 250));
    ASSERT_EQ(FetchEventTimes(logMgmt, chip::Span<ReportedEventTime>(eventTimes)), 1u);
    EXPECT_TRUE(eventTimes[0].mTimestamp.IsEpoch());
    EXPECT_EQ(eventTimes[0].mTimestamp.mValue, kSyncedEpochTime.count() - 2000);
}

TEST_F(TestEventLoggingClockSync, SystemEventKeepsSystemTimestampWhileClockIsNotSynced)
{
    chip::app::EventManagement & logMgmt = chip::app::EventManagement::GetInstance();
    mClock.Advance(chip::System::Clock::Milliseconds64(1500));
    LogLivenessEvent(logMgmt);
    mClock.Advance(chip::System::Clock::Milliseconds64(2000));

    ReportedEventTime eventTimes[1];
    ASSERT_EQ(FetchEventTimes(logMgmt, chip::Span<ReportedEventTime>(eventTimes)), 1u);
    EXPECT_TRUE(eventTimes[0].mTimestamp.IsSystem());
    EXPECT_EQ(eventTimes[0].mTimestamp.mValue, 1500u);
}

// Photon: the hooks that feed cloud reporting.
size_t gAttributeHookCalls = 0;
size_t gEventHookCalls     = 0;
chip::app::AttributePathParams gHookAttributePath;
chip::app::ConcreteEventPath gHookEventPath;
chip::EventNumber gHookEventNumber = 0;

class TestPhotonReporting : public TestEventLogging
{
public:
    void SetUp() override
    {
        TestEventLogging::SetUp();
        gAttributeHookCalls = 0;
        gEventHookCalls     = 0;
        chip::app::PhotonReporting::Hooks hooks;
        hooks.attributeChanged = [](const chip::app::AttributePathParams & path) {
            gAttributeHookCalls++;
            gHookAttributePath = path;
        };
        hooks.eventLogged = [](const chip::app::ConcreteEventPath & path, chip::FabricIndex, chip::app::PriorityLevel,
                               chip::EventNumber eventNumber, const chip::app::Timestamp &) {
            gEventHookCalls++;
            gHookEventPath   = path;
            gHookEventNumber = eventNumber;
        };
        chip::app::PhotonReporting::SetHooks(hooks);
    }

    void TearDown() override
    {
        chip::app::PhotonReporting::SetHooks({});
        TestEventLogging::TearDown();
    }
};

TEST_F(TestPhotonReporting, AttributeChangeReachesHookOnce)
{
    // The way every cluster reports a change in 1.6: the data model provider's listener.
    chip::app::DataModel::AttributeChangeListener & listener = chip::app::InteractionModelEngine::GetInstance()->GetReportingEngine();
    const chip::app::ConcreteAttributePath path(kTestEndpointId1, kLivenessClusterId, 7);

    listener.OnAttributeChanged(path, chip::app::DataModel::AttributeChangeType::kReportable);
    EXPECT_EQ(gAttributeHookCalls, 1u);
    EXPECT_EQ(gHookAttributePath.mEndpointId, path.mEndpointId);
    EXPECT_EQ(gHookAttributePath.mClusterId, path.mClusterId);
    EXPECT_EQ(gHookAttributePath.mAttributeId, path.mAttributeId);
}

TEST_F(TestPhotonReporting, EventReachesHookOnce)
{
    chip::app::EventManagement & logMgmt = chip::app::EventManagement::GetInstance();
    // LogEvent uses this number for the next event, then moves on to the one after.
    const chip::EventNumber expectedNumber = logMgmt.GetLastEventNumber();
    LogLivenessEvent(logMgmt);
    EXPECT_EQ(gEventHookCalls, 1u);
    EXPECT_EQ(gHookEventPath.mClusterId, kLivenessClusterId);
    EXPECT_EQ(gHookEventPath.mEventId, kLivenessChangeEvent);
    EXPECT_EQ(gHookEventNumber, expectedNumber);
}

} // namespace
