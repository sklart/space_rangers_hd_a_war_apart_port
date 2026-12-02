#pragma once

namespace srhd_awa::platform::e2e515_save_checkpoint {
void ObserveCurrentWorld(const char* phase);
}

namespace srhd_awa::platform {
// The host probe entry point also links against retained campaign objects.
namespace save_checkpoint = e2e515_save_checkpoint;
}
