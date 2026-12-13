import { afterEach, describe, expect, it, vi } from 'vitest';
import {
  api,
  ApiError,
  apiRequest,
  getCsrfToken,
  setCsrfToken,
  setUnauthorizedHandler,
} from '@/api/client';

describe('apiClient', () => {
  afterEach(() => {
    vi.restoreAllMocks();
    setCsrfToken('');
    setUnauthorizedHandler(null);
  });

  it('caches csrf_token from /api/v1/me and attaches X-CSRF-Token on mutating requests', async () => {
    const fetchMock = vi
      .spyOn(globalThis, 'fetch')
      .mockResolvedValueOnce(
        new Response(
          JSON.stringify({
            user: { id: 1, role: 'user', display_name: 'Alice', email: 'a@example.com' },
            csrf_token: 'csrf-secret-123',
            limits: {
              min_poll_interval_seconds: 60,
              max_poll_interval_seconds: 86400,
              default_poll_interval_seconds: 900,
              max_feeds_per_user: 50,
              max_webhooks_per_user: 10,
              max_llm_calls_per_article: 3,
            },
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        ),
      )
      .mockResolvedValueOnce(
        new Response(JSON.stringify({ feeds: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        }),
      )
      .mockResolvedValueOnce(new Response(null, { status: 204 }));

    const me = await api.getMe();
    expect(me.csrf_token).toBe('csrf-secret-123');
    expect(getCsrfToken()).toBe('csrf-secret-123');

    // GET should NOT send X-CSRF-Token
    await api.listFeeds();
    const getCallHeaders = (fetchMock.mock.calls[1][1]?.headers ?? {}) as Record<string, string>;
    expect(getCallHeaders['X-CSRF-Token']).toBeUndefined();

    // DELETE MUST send X-CSRF-Token and handle 204 cleanly
    await expect(api.deleteFeed(42)).resolves.toBeUndefined();
    const delCallHeaders = (fetchMock.mock.calls[2][1]?.headers ?? {}) as Record<string, string>;
    expect(delCallHeaders['X-CSRF-Token']).toBe('csrf-secret-123');
    expect(fetchMock.mock.calls[2][1]?.credentials).toBe('include');
  });

  it('parses backend error envelope and invokes unauthorized handler on 401', async () => {
    const on401 = vi.fn();
    setUnauthorizedHandler(on401);

    vi.spyOn(globalThis, 'fetch').mockResolvedValueOnce(
      new Response(
        JSON.stringify({
          error: {
            code: 'unauthorized',
            message: 'authentication required',
          },
        }),
        { status: 401, headers: { 'content-type': 'application/json' } },
      ),
    );

    await expect(apiRequest('/api/v1/feeds')).rejects.toMatchObject({
      name: 'ApiError',
      status: 401,
      code: 'unauthorized',
      message: 'authentication required',
    } satisfies Partial<ApiError>);
    expect(on401).toHaveBeenCalledTimes(1);
  });

  it('clears csrf_token on logout even if backend returns 401 without firing unauthorized handler', async () => {
    const on401 = vi.fn();
    setUnauthorizedHandler(on401);
    setCsrfToken('csrf-stale');

    vi.spyOn(globalThis, 'fetch').mockResolvedValueOnce(
      new Response(
        JSON.stringify({
          error: { code: 'unauthorized', message: 'session already expired' },
        }),
        { status: 401, headers: { 'content-type': 'application/json' } },
      ),
    );

    await expect(api.logout()).rejects.toMatchObject({ status: 401 });
    expect(getCsrfToken()).toBe('');
    expect(on401).not.toHaveBeenCalled();
  });

  it('queries admin feeds and feed articles with expected parameters', async () => {
    const fetchMock = vi
      .spyOn(globalThis, 'fetch')
      .mockResolvedValueOnce(
        new Response(JSON.stringify({ feeds: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        }),
      )
      .mockResolvedValueOnce(
        new Response(JSON.stringify({ articles: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        }),
      );

    await api.adminListFeeds({ user_id: 7, q: 'has_tag', limit: 50, offset: 10 });
    expect(fetchMock.mock.calls[0][0]).toBe(
      '/api/v1/admin/feeds?user_id=7&q=has_tag&limit=50&offset=10',
    );

    await api.adminListFeedArticles(99, 25, 0);
    expect(fetchMock.mock.calls[1][0]).toBe('/api/v1/admin/feeds/99/articles?limit=25&offset=0');
  });
});
