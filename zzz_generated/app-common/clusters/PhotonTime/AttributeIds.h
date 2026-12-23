// DO NOT EDIT MANUALLY - Generated file
//
// Identifier constant values for cluster PhotonTime (cluster code: 367524870/0x15E7FC06)
// based on src/controller/data_model/controller-clusters.matter
#pragma once

#include <clusters/shared/GlobalIds.h>
#include <lib/core/DataModelTypes.h>

namespace chip {
namespace app {
namespace Clusters {
namespace PhotonTime {
namespace Attributes {

// Total number of attributes supported by the cluster, including global attributes
inline constexpr uint32_t kAttributesCount = 10;

namespace PosixRule {
inline constexpr AttributeId Id = 0x00000001;
} // namespace PosixRule

namespace RuleSource {
inline constexpr AttributeId Id = 0x00000002;
} // namespace RuleSource

namespace UTCOffset {
inline constexpr AttributeId Id = 0x00000003;
} // namespace UTCOffset

namespace DSTActive {
inline constexpr AttributeId Id = 0x00000004;
} // namespace DSTActive

namespace ZoneName {
inline constexpr AttributeId Id = 0x00000005;
} // namespace ZoneName

namespace GeneratedCommandList {
inline constexpr AttributeId Id = Globals::Attributes::GeneratedCommandList::Id;
} // namespace GeneratedCommandList

namespace AcceptedCommandList {
inline constexpr AttributeId Id = Globals::Attributes::AcceptedCommandList::Id;
} // namespace AcceptedCommandList

namespace AttributeList {
inline constexpr AttributeId Id = Globals::Attributes::AttributeList::Id;
} // namespace AttributeList

namespace FeatureMap {
inline constexpr AttributeId Id = Globals::Attributes::FeatureMap::Id;
} // namespace FeatureMap

namespace ClusterRevision {
inline constexpr AttributeId Id = Globals::Attributes::ClusterRevision::Id;
} // namespace ClusterRevision

} // namespace Attributes
} // namespace PhotonTime
} // namespace Clusters
} // namespace app
} // namespace chip
