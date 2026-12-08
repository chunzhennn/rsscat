#pragma once

#include <string>
#include <string_view>

namespace librss::detail {

[[nodiscard]] std::string resolve_relative_url(std::string_view base_url,
                                               std::string_view relative_url);

[[nodiscard]] std::string normalize_url_for_identity(std::string_view url,
                                                     bool strip_tracking_params);

} // namespace librss::detail
