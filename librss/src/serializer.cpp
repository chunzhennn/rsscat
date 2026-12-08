#include <librss/serializer.hpp>

#include "format/atom1.hpp"
#include "format/rss2.hpp"

#include <format>

namespace librss {

std::expected<std::string, Error> serialize_rss2(const Feed& feed,
                                                 const SerializeOptions& options) {
    return detail::format::serialize_rss2_feed(feed, options);
}

std::expected<std::string, Error> serialize_atom1(const Feed& feed,
                                                  const SerializeOptions& options) {
    return detail::format::serialize_atom1_feed(feed, options);
}

std::expected<std::string, Error> serialize(const Feed& feed,
                                            FeedFormat target_format,
                                            const SerializeOptions& options) {
    switch (target_format) {
    case FeedFormat::Rss2:
        return serialize_rss2(feed, options);
    case FeedFormat::Atom1:
        return serialize_atom1(feed, options);
    case FeedFormat::Rss1:
    case FeedFormat::Unknown:
        return std::unexpected(
            Error{ErrorCode::InvalidFormatTarget,
                  std::format("Serialization to format '{}' is not supported (use Rss2 or Atom1)",
                              target_format),
                  {}});
    }
    return std::unexpected(
        Error{ErrorCode::InvalidFormatTarget, "Invalid serialization target format", {}});
}

} // namespace librss
