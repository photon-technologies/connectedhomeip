// DO NOT EDIT MANUALLY - Generated file
//
// Cluster metadata information for cluster PhotonTime (cluster code: 367524870/0x15E7FC06)
// based on src/controller/data_model/controller-clusters.matter
#pragma once

#include <optional>

#include <app/data-model-provider/ClusterMetadataProvider.h>
#include <app/data-model-provider/MetadataTypes.h>
#include <clusters/PhotonTime/Ids.h>
#include <clusters/PhotonTime/Metadata.h>

namespace chip {
namespace app {
namespace DataModel {

template <>
struct ClusterMetadataProvider<DataModel::AttributeEntry, Clusters::PhotonTime::Id>
{
    static constexpr std::optional<DataModel::AttributeEntry> EntryFor(AttributeId attributeId)
    {
        using namespace Clusters::PhotonTime::Attributes;
        switch (attributeId)
        {
        case PosixRule::Id:
            return PosixRule::kMetadataEntry;
        case RuleSource::Id:
            return RuleSource::kMetadataEntry;
        case UTCOffset::Id:
            return UTCOffset::kMetadataEntry;
        case DSTActive::Id:
            return DSTActive::kMetadataEntry;
        case ZoneName::Id:
            return ZoneName::kMetadataEntry;
        default:
            return std::nullopt;
        }
    }
};

template <>
struct ClusterMetadataProvider<DataModel::AcceptedCommandEntry, Clusters::PhotonTime::Id>
{
    static constexpr std::optional<DataModel::AcceptedCommandEntry> EntryFor(CommandId commandId)
    {
        using namespace Clusters::PhotonTime::Commands;
        switch (commandId)
        {
        case SetTimeZone::Id:
            return SetTimeZone::kMetadataEntry;

        default:
            return std::nullopt;
        }
    }
};

} // namespace DataModel
} // namespace app
} // namespace chip
