module;

#include <librss/librss.hpp>

export module librss;

export namespace librss {

using ::librss::Version;
using ::librss::version;
using ::librss::version_string;

using ::librss::ErrorCode;
using ::librss::SourceLocation;
using ::librss::Error;
using ::librss::DiagnosticSeverity;
using ::librss::Diagnostic;
using ::librss::to_string;
using ::librss::format_error;
using ::librss::format_diagnostic;

using ::librss::FeedFormat;
using ::librss::TextType;
using ::librss::Timestamp;
using ::librss::Text;
using ::librss::Person;
using ::librss::Link;
using ::librss::Category;
using ::librss::Enclosure;
using ::librss::MediaThumbnail;
using ::librss::MediaContent;
using ::librss::Image;
using ::librss::ExtensionAttribute;
using ::librss::ExtensionNode;

using ::librss::Item;
using ::librss::FeedMetadata;
using ::librss::Feed;

using ::librss::ParseMode;
using ::librss::ParseLimits;
using ::librss::ParseOptions;
using ::librss::SerializeOptions;

using ::librss::ParseOutput;
using ::librss::DiagnosticCallback;
using ::librss::ItemStreamCallback;
using ::librss::parse;
using ::librss::parse_with_diagnostics;
using ::librss::parse_stream;
using ::librss::parse_timestamp;

using ::librss::serialize_rss2;
using ::librss::serialize_atom1;
using ::librss::serialize;
using ::librss::format_timestamp_rfc822;
using ::librss::format_timestamp_rfc3339;

using ::librss::DiscoveredFeed;
using ::librss::discover_feeds;
using ::librss::resolve_url;

using ::librss::IdentityOptions;
using ::librss::item_identity_key;
using ::librss::item_content_hash;
using ::librss::UpdatedItem;
using ::librss::FeedDiff;
using ::librss::DiffOptions;
using ::librss::ItemKeyExtractor;
using ::librss::diff_feeds;

} // namespace librss
