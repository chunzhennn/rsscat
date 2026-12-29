import type {
  AdminFeed,
  AdminGlobalStats,
  ApiErrorEnvelope,
  AuditLog,
  Delivery,
  DiscoveredFeed,
  DslPreviewResponse,
  DslReference,
  DslValidationResult,
  Feed,
  FeedFetchSummary,
  FeedInput,
  LlmConfigUpdateInput,
  LlmMetadata,
  LlmPresetTestResult,
  MeResponse,
  PushChannel,
  SeenArticle,
  User,
  UserAdminSummary,
  UserRole,
  Webhook,
  WebhookPayloadInput,
  WebhookPreset,
  WebhookTestResult,
} from './types';

export class ApiError extends Error {
  readonly status: number;
  readonly code: string;
  readonly details?: unknown;

  constructor(status: number, code: string, message: string, details?: unknown) {
    super(message);
    this.name = 'ApiError';
    this.status = status;
    this.code = code;
    this.details = details;
  }
}

let cachedCsrfToken = '';
let onUnauthorizedHandler: (() => void) | null = null;

export function setCsrfToken(token: string) {
  cachedCsrfToken = token;
}

export function getCsrfToken(): string {
  return cachedCsrfToken;
}

export function setUnauthorizedHandler(fn: (() => void) | null) {
  onUnauthorizedHandler = fn;
}

interface RequestOptions {
  method?: 'GET' | 'POST' | 'PUT' | 'PATCH' | 'DELETE';
  body?: unknown;
  skipUnauthorizedRedirect?: boolean;
}

export async function apiRequest<T>(path: string, options: RequestOptions = {}): Promise<T> {
  const method = options.method ?? 'GET';
  const headers: Record<string, string> = {
    Accept: 'application/json',
  };

  if (options.body !== undefined) {
    headers['Content-Type'] = 'application/json';
  }
  if (method !== 'GET' && cachedCsrfToken) {
    headers['X-CSRF-Token'] = cachedCsrfToken;
  }

  const res = await fetch(path, {
    method,
    credentials: 'include',
    headers,
    body: options.body !== undefined ? JSON.stringify(options.body) : undefined,
  });

  if (res.status === 204) {
    return undefined as T;
  }

  let parsed: unknown = null;
  const contentType = res.headers.get('content-type') || '';
  if (contentType.includes('application/json')) {
    parsed = await res.json().catch(() => null);
  } else {
    const raw = await res.text().catch(() => '');
    parsed = raw ? { error: { code: 'http_error', message: raw } } : null;
  }

  if (!res.ok) {
    const env = (parsed ?? {}) as ApiErrorEnvelope;
    const code = env.error?.code || `http_${res.status}`;
    const message = env.error?.message || `请求失败 (${res.status})`;
    if (res.status === 401 && !options.skipUnauthorizedRedirect && onUnauthorizedHandler) {
      onUnauthorizedHandler();
    }
    throw new ApiError(res.status, code, message, env.error?.details);
  }

  return parsed as T;
}

export const api = {
  // Auth
  async getMe(): Promise<MeResponse> {
    const res = await apiRequest<MeResponse>('/api/v1/me', { skipUnauthorizedRedirect: true });
    setCsrfToken(res.csrf_token);
    return res;
  },
  async logout(): Promise<{ ok: boolean; end_session_url?: string }> {
    try {
      return await apiRequest<{ ok: boolean; end_session_url?: string }>('/api/v1/auth/logout', {
        method: 'POST',
        body: {},
        skipUnauthorizedRedirect: true,
      });
    } finally {
      setCsrfToken('');
    }
  },
  loginUrl(redirect = '/'): string {
    return `/api/v1/auth/login?redirect=${encodeURIComponent(redirect)}`;
  },

  // Feeds
  discoverFeeds(url: string) {
    return apiRequest<{ feeds: DiscoveredFeed[] }>('/api/v1/feeds/discover', {
      method: 'POST',
      body: { url },
    });
  },
  listFeeds(limit = 100, offset = 0) {
    return apiRequest<{ feeds: Feed[] }>(`/api/v1/feeds?limit=${limit}&offset=${offset}`);
  },
  getFeed(id: number) {
    return apiRequest<{ feed: Feed }>(`/api/v1/feeds/${id}`);
  },
  createFeed(input: FeedInput) {
    return apiRequest<{ feed: Feed; dsl_warnings: DslValidationResult['issues'] }>('/api/v1/feeds', {
      method: 'POST',
      body: input,
    });
  },
  updateFeed(id: number, input: Partial<FeedInput>) {
    return apiRequest<{ feed: Feed; dsl_warnings: DslValidationResult['issues'] }>(
      `/api/v1/feeds/${id}`,
      {
        method: 'PATCH',
        body: input,
      },
    );
  },
  deleteFeed(id: number) {
    return apiRequest<void>(`/api/v1/feeds/${id}`, { method: 'DELETE' });
  },
  fetchFeedNow(id: number, sync = true) {
    return apiRequest<FeedFetchSummary>(`/api/v1/feeds/${id}/fetch?sync=${sync ? 'true' : 'false'}`, {
      method: 'POST',
      body: {},
    });
  },
  listFeedArticles(id: number, limit = 50, offset = 0) {
    return apiRequest<{ articles: SeenArticle[] }>(
      `/api/v1/feeds/${id}/articles?limit=${limit}&offset=${offset}`,
    );
  },

  // DSL
  getDslReference() {
    return apiRequest<DslReference>('/api/v1/dsl/reference');
  },
  validateDsl(rules: { filter_expr: string; title_expr: string; description_expr: string }) {
    return apiRequest<DslValidationResult>('/api/v1/dsl/validate', {
      method: 'POST',
      body: rules,
    });
  },
  previewDsl(payload: {
    filter_expr: string;
    title_expr: string;
    description_expr: string;
    dry_run_llm: boolean;
    max_items?: number;
    feed_id?: number;
    feed_url?: string;
    custom_namespaces?: Record<string, string>;
    article?: Record<string, unknown>;
  }) {
    return apiRequest<DslPreviewResponse>('/api/v1/dsl/preview', {
      method: 'POST',
      body: payload,
    });
  },

  // Shared group push channels (safe view for all members)
  listChannels() {
    return apiRequest<{ channels: PushChannel[] }>('/api/v1/channels');
  },

  // Webhooks (admin group channel config)
  getWebhookPresets() {
    return apiRequest<{ presets: WebhookPreset[] }>('/api/v1/webhooks/presets');
  },
  listWebhooks(limit = 100, offset = 0) {
    return apiRequest<{ webhooks: Webhook[] }>(`/api/v1/webhooks?limit=${limit}&offset=${offset}`);
  },
  createWebhook(input: WebhookPayloadInput) {
    return apiRequest<{ webhook: Webhook }>('/api/v1/webhooks', {
      method: 'POST',
      body: input,
    });
  },
  updateWebhook(id: number, input: Partial<WebhookPayloadInput>) {
    return apiRequest<{ webhook: Webhook }>(`/api/v1/webhooks/${id}`, {
      method: 'PATCH',
      body: input,
    });
  },
  deleteWebhook(id: number) {
    return apiRequest<void>(`/api/v1/webhooks/${id}`, { method: 'DELETE' });
  },
  testWebhook(id: number) {
    return apiRequest<WebhookTestResult>(`/api/v1/webhooks/${id}/test`, {
      method: 'POST',
      body: {},
    });
  },

  // Deliveries
  listDeliveries(params: { feed_id?: number; webhook_id?: number; status?: string; limit?: number; offset?: number } = {}) {
    const qs = new URLSearchParams();
    if (params.feed_id) qs.set('feed_id', String(params.feed_id));
    if (params.webhook_id) qs.set('webhook_id', String(params.webhook_id));
    if (params.status) qs.set('status', params.status);
    qs.set('limit', String(params.limit ?? 50));
    qs.set('offset', String(params.offset ?? 0));
    return apiRequest<{ deliveries: Delivery[] }>(`/api/v1/deliveries?${qs.toString()}`);
  },
  retryDelivery(id: number) {
    return apiRequest<{ queued: boolean; delivery_id: number }>(`/api/v1/deliveries/${id}/retry`, {
      method: 'POST',
      body: {},
    });
  },

  // Admin
  adminListUsers(q = '', limit = 100, offset = 0) {
    const qs = new URLSearchParams({ q, limit: String(limit), offset: String(offset) });
    return apiRequest<{ users: UserAdminSummary[] }>(`/api/v1/admin/users?${qs.toString()}`);
  },
  adminUpdateUser(id: number, body: { role?: UserRole; is_active?: boolean }) {
    return apiRequest<{ user: User }>(`/api/v1/admin/users/${id}`, {
      method: 'PATCH',
      body,
    });
  },
  adminListFeeds(params: { user_id?: number; q?: string; limit?: number; offset?: number } = {}) {
    const qs = new URLSearchParams();
    if (params.user_id !== undefined) qs.set('user_id', String(params.user_id));
    if (params.q) qs.set('q', params.q);
    qs.set('limit', String(params.limit ?? 100));
    qs.set('offset', String(params.offset ?? 0));
    return apiRequest<{ feeds: AdminFeed[] }>(`/api/v1/admin/feeds?${qs.toString()}`);
  },
  adminGetFeed(id: number) {
    return apiRequest<{ feed: AdminFeed }>(`/api/v1/admin/feeds/${id}`);
  },
  adminListFeedArticles(id: number, limit = 50, offset = 0) {
    return apiRequest<{ articles: SeenArticle[] }>(
      `/api/v1/admin/feeds/${id}/articles?limit=${limit}&offset=${offset}`,
    );
  },
  adminStats() {
    return apiRequest<AdminGlobalStats>('/api/v1/admin/stats');
  },
  adminLlm() {
    return apiRequest<LlmMetadata>('/api/v1/admin/llm');
  },
  adminUpdateLlm(payload: LlmConfigUpdateInput) {
    return apiRequest<{ saved: boolean; llm: LlmMetadata }>('/api/v1/admin/llm', {
      method: 'PUT',
      body: payload,
    });
  },
  adminTestLlmPreset(payload: { preset: string; text?: string }) {
    return apiRequest<LlmPresetTestResult>('/api/v1/admin/llm/test', {
      method: 'POST',
      body: payload,
    });
  },
  adminReloadLlm() {
    return apiRequest<{ reloaded: boolean; llm: LlmMetadata }>('/api/v1/admin/llm/reload', {
      method: 'POST',
      body: {},
    });
  },
  adminAuditLogs(limit = 100, offset = 0) {
    return apiRequest<{ audit_logs: AuditLog[] }>(
      `/api/v1/admin/audit-logs?limit=${limit}&offset=${offset}`,
    );
  },
};
