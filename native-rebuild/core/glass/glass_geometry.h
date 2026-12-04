#pragma once

#include "core/glass/glass_types.h"

namespace sillune::glass {

MaterialCoordinates ComputeMaterialCoordinates(const PhysicalRect& owner,
                                               const PhysicalRect& background,
                                               int padding);

}  // namespace sillune::glass
