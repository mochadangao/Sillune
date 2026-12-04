#pragma once

#include "core/settings/settings_types.h"

namespace sillune::settings {

class ConfigMigrator final {
public:
    static SettingsSnapshot Migrate(SettingsSnapshot value);
};

}  // namespace sillune::settings
