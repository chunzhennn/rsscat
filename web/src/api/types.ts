export type UserRole = 'user' | 'admin';

export interface User {
  id: number;
  issuer: string;
  subject: string;
  email: string;
  display_name: string;
  avatar_url: string;
  role: UserRole;
  is_active: boolean;
  created_at: number;
  last_login_at: number;
}

export interface UserAdminSummary extends User {
  feed_count: number;
  webhook_count: number;
  delivery_count: number;
  llm_calls_24h: number;
}

export interface UserLimits {
  min_poll_interval_seconds: number;
  max_poll_interval_seconds: number;
  default_poll_interval_seconds: number;
  max_feeds_per_user: number;
  max_webhooks_per_user: number;
  max_llm_calls_per_article: number;
}

export interface MeResponse {
  user: User;
  csrf_token: string;
  limits: UserLimits;
}

export interface PushChannel {
  id: number;
  name: string;
  is_default: boolean;
  is_enabled: boolean;
}

export interface Webhook {
  id: number;
  name: string;
  url: string;
  http_method: string;
  headers: Record<string, string>;
  body_template: string;
  has_signing_secret: boolean;
  timeout_ms: number;
  is_enabled: boolean;
  is_shared: boolean;
  is_default: boolean;
  created_at: number;
  updated_at: number;
}

export interface WebhookPreset {
  id: string;
  name: string;
  http_method: string;
  headers: Record<string, string>;
  body_template: string;
  description: string;
}

export interface WebhookPayloadInput {
  name: string;
  url: string;
  http_method: string;
  headers: Record<string, string>;
  body_template: string;
  signing_secret?: string | null;
  timeout_ms: number;
  is_enabled: boolean;
  is_shared?: boolean;
  is_default?: boolean;
}

export interface WebhookTestResult {
  ok: boolean;
  http_status: number;
  latency_ms: number;
  response_snippet: string;
  error: string;
}

export interface DiscoveredFeed {
  url: string;
  title: string;
  format: string;
  mime_type: string;
}

export interface Feed {
  id: number;
  webhook_id: number | null;
  name: string;
  feed_url: string;
  site_url: string;
  interval_seconds: number;
  is_enabled: boolean;
  skip_initial_items: boolean;
  notify_on_update: boolean;
  filter_expr: string;
  title_expr: string;
  description_expr: string;
  is_seeded: boolean;
  next_fetch_at: number;
  last_fetch_at: number | null;
  last_success_at: number | null;
  last_error: string;
  consecutive_failures: number;
  created_at: number;
  updated_at: number;
}

export interface FeedInput {
  name: string;
  feed_url: string;
  site_url?: string;
  webhook_id?: number | null;
  interval_seconds: number;
  is_enabled: boolean;
  skip_initial_items: boolean;
  notify_on_update: boolean;
  filter_expr: string;
  title_expr: string;
  description_expr: string;
}

export interface FeedFetchSummary {
  not_modified: boolean;
  seeded: boolean;
  items_parsed: number;
  items_new: number;
  items_matched: number;
  deliveries_enqueued: number;
  eval_errors: number;
  error: string;
}

export interface SeenArticle {
  id: number;
  feed_id: number;
  identity_key: string;
  article_url: string;
  raw_title: string;
  published_at: number | null;
  matched: boolean;
  rendered_title: string;
  rendered_description: string;
  eval_error: string;
  first_seen_at: number;
  last_seen_at: number;
}

export type DeliveryStatus = 'pending' | 'retrying' | 'succeeded' | 'failed';

export interface Delivery {
  id: number;
  feed_id: number;
  article_id: number | null;
  webhook_id: number | null;
  article_title?: string;
  article_url?: string;
  channel_name?: string;
  is_shared_channel?: boolean;
  target_url: string;
  http_method: string;
  request_headers: Record<string, string>;
  request_body: string;
  signed: boolean;
  timeout_ms: number;
  status: DeliveryStatus;
  attempt_count: number;
  max_attempts: number;
  next_attempt_at: number;
  last_http_status: number | null;
  last_error: string;
  created_at: number;
  completed_at: number | null;
}

export interface DslValidationIssue {
  field: 'filter_expr' | 'title_expr' | 'description_expr' | string;
  severity: 'error' | 'warning';
  line: number;
  column: number;
  message: string;
}

export interface DslValidationResult {
  valid: boolean;
  issues: DslValidationIssue[];
}

export interface DslFunctionSpec {
  name: string;
  signature: string;
  description: string;
  example: string;
}

export interface DslExampleSpec {
  name: string;
  filter_expr: string;
  title_expr: string;
  description_expr: string;
}

export interface LlmPresetMetadata {
  name: string;
  mode: string;
  description: string;
  is_default_abstract: boolean;
  max_input_chars: number;
  provider?: string;
  model?: string;
  max_tokens?: number;
  temperature?: number;
}

export interface LlmProviderMetadata {
  name: string;
  protocol: string;
  base_url: string;
  has_api_key: boolean;
  timeout_ms: number;
  max_retries: number;
}

export interface LlmMetadata {
  default_abstract_preset: string;
  max_calls_per_article: number;
  max_calls_per_user_per_hour: number;
  max_concurrent_requests?: number;
  presets: LlmPresetMetadata[];
  providers?: LlmProviderMetadata[];
}

export interface DslReference {
  syntax: {
    operators: string[];
    template_strings: string;
    method_syntax: string;
    short_circuit: string;
  };
  variables: {
    shortcuts: string[];
    article: string[];
    feed: string[];
  };
  functions: DslFunctionSpec[];
  examples: DslExampleSpec[];
  llm?: LlmMetadata;
}

export interface DslPreviewItem {
  article_title: string;
  article_link: string;
  ok: boolean;
  error?: string;
  matched?: boolean;
  title?: string;
  description?: string;
  llm_calls?: number;
  fetched_article?: boolean;
  trace?: string[];
}

export interface DslPreviewResponse {
  validation: DslValidationResult;
  dry_run_llm: boolean;
  results: DslPreviewItem[];
}

export interface AdminGlobalStats {
  total_users: number;
  active_users: number;
  total_feeds: number;
  enabled_feeds: number;
  failing_feeds: number;
  total_webhooks: number;
  pending_deliveries: number;
  failed_deliveries_24h: number;
  succeeded_deliveries_24h: number;
  llm_calls_24h: number;
  llm_errors_24h: number;
}

export interface AuditLog {
  id: number;
  actor_user_id: number | null;
  action: string;
  target_type: string;
  target_id: string;
  detail: unknown;
  created_at: number;
}

export interface ApiErrorEnvelope {
  error?: {
    code: string;
    message: string;
    details?: unknown;
  };
}
