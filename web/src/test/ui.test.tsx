import React from 'react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { MemoryRouter, Navigate, Route, Routes } from 'react-router-dom';
import { QueryClient, QueryClientProvider } from '@tanstack/react-query';
import { getCsrfToken } from '@/api/client';
import { MascotProvider } from '@/mascot/MascotContext';
import { FloatingMascot } from '@/mascot/FloatingMascot';
import { AuthProvider, useAuth } from '@/auth/AuthContext';
import { AppShell } from '@/components/AppShell';
import { LoginPage } from '@/pages/LoginPage';
import { FeedsPage } from '@/pages/FeedsPage';
import { DslStudioPage } from '@/pages/DslStudioPage';
import { AdminPage } from '@/pages/AdminPage';

function renderWithProviders(ui: React.ReactNode, initialEntries = ['/']) {
  const qc = new QueryClient({
    defaultOptions: { queries: { retry: false } },
  });
  return render(
    <QueryClientProvider client={qc}>
      <MascotProvider>
        <AuthProvider>
          <MemoryRouter initialEntries={initialEntries}>{ui}</MemoryRouter>
        </AuthProvider>
      </MascotProvider>
    </QueryClientProvider>,
  );
}

describe('Xiaodouni CTF Blog Bot UI', () => {
  beforeEach(() => {
    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input) => {
      const url = typeof input === 'string' ? input : input.toString();
      if (url.includes('/mascot/manifest.json')) {
        return new Response('', { status: 404 });
      }
      if (url.includes('/api/v1/me')) {
        return new Response(
          JSON.stringify({ error: { code: 'unauthorized', message: 'not logged in' } }),
          { status: 401, headers: { 'content-type': 'application/json' } },
        );
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });
  });

  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('renders the iconic Xiaodouni greeting and CTF team copy on LoginPage', async () => {
    renderWithProviders(<LoginPage />, ['/login']);
    expect(await screen.findByText('人，猫想看你的 blog。')).toBeInTheDocument();
    expect(await screen.findByRole('button', { name: /登录登记我的博客/ })).toBeInTheDocument();
    expect(screen.getByText('生活日常不上群')).toBeInTheDocument();
    const img = screen.getByRole('img', { name: '小豆泥 (welcome)' });
    expect(img).toHaveAttribute('src', '/mascot/welcome.png');
  });

  it('pets FloatingMascot and switches speech bubble line', async () => {
    const user = userEvent.setup();
    renderWithProviders(<FloatingMascot />);
    const petBtn = screen.getByRole('button', { name: '摸摸小豆泥' });
    expect(screen.getByText(/今天写新 blog 了吗/)).toBeInTheDocument();

    await user.click(petBtn);
    expect(screen.getByText('已摸猫 1 次')).toBeInTheDocument();
  });

  it('renders FeedsPage with admin-configured QQ group channel and discovers member blogs', async () => {
    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input) => {
      const url = typeof input === 'string' ? input : input.toString();
      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/me')) {
        return new Response(
          JSON.stringify({
            user: {
              id: 1,
              issuer: 'https://sso.example.com',
              subject: 'alice',
              email: 'alice@ctf.test',
              display_name: 'Alice',
              avatar_url: '',
              role: 'user',
              is_active: true,
              created_at: 1700000000,
              last_login_at: 1700000000,
            },
            csrf_token: 'tok-1',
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
        );
      }
      if (url.includes('/api/v1/channels')) {
        return new Response(
          JSON.stringify({
            channels: [
              {
                id: 2,
                name: '战队招新交流群',
                is_default: true,
                is_enabled: true,
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/feeds/discover')) {
        return new Response(
          JSON.stringify({
            feeds: [
              {
                url: 'https://alice.ctf.blog/atom.xml',
                title: 'Alice CTF Writeups',
                format: 'atom',
                mime_type: 'application/atom+xml',
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/feeds')) {
        return new Response(
          JSON.stringify({
            feeds: [
              {
                id: 10,
                webhook_id: 2,
                name: 'Alice 的安全笔记',
                feed_url: 'https://alice.example.com/atom.xml',
                site_url: 'https://alice.example.com',
                interval_seconds: 1800,
                is_enabled: true,
                skip_initial_items: true,
                notify_on_update: false,
                filter_expr:
                  'not (has_tag("生活") or has_tag("日常") or has_tag("随笔") or icontains(title, "日常") or icontains(title, "碎碎念"))',
                title_expr: '',
                description_expr: '',
                is_seeded: true,
                next_fetch_at: 1700001800,
                last_fetch_at: 1700000000,
                last_success_at: 1700000000,
                last_error: '',
                consecutive_failures: 0,
                created_at: 1700000000,
                updated_at: 1700000000,
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const user = userEvent.setup();
    renderWithProviders(<FeedsPage />, ['/feeds']);

    expect(await screen.findByText('Alice 的安全笔记')).toBeInTheDocument();
    expect(screen.getByText('已过滤生活日常')).toBeInTheDocument();
    expect(screen.getByText('已接入群推送：战队招新交流群')).toBeInTheDocument();
    expect(screen.queryByRole('tab', { name: /全队博客与规则/ })).not.toBeInTheDocument();

    const input = screen.getByPlaceholderText(/粘贴你的博客主页或 RSS 地址/);
    await user.type(input, 'https://alice.ctf.blog');
    await user.click(screen.getByRole('button', { name: /自动识别博客/ }));
    expect(await screen.findByText('Alice CTF Writeups')).toBeInTheDocument();
  });

  it('renders comprehensive DSL docs (functions, constants, operators, LLM summary) and 500-char truncate default', async () => {
    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input) => {
      const url = typeof input === 'string' ? input : input.toString();
      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/feeds')) {
        return new Response(JSON.stringify({ feeds: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/dsl/reference')) {
        return new Response(
          JSON.stringify({
            syntax: {
              constants: ['true', 'false', 'null'],
              operators: ['and / &&', 'or / ||', 'not / !', '??'],
              template_strings: 'Use backticks',
              method_syntax: 'x.fn()',
              short_circuit: 'short circuit',
            },
            variables: {
              shortcuts: ['title', 'link', 'summary', 'content', 'plain_content', 'author', 'authors', 'tags'],
              article: ['article.id', 'article.word_count'],
              feed: ['feed.title', 'feed.url'],
            },
            functions: [
              {
                name: 'truncate',
                signature: 'truncate(text, max_chars)',
                description: 'UTF-8 character-safe truncation',
                example: 'truncate(plain_content, 500)',
              },
              {
                name: 'llm_abstract',
                signature: 'llm_abstract(...text)',
                description: 'Summarize using default preset',
                example: 'llm_abstract(title, plain_content)',
              },
              {
                name: 'llm_match',
                signature: 'llm_match(preset, ...text)',
                description: 'Boolean classifier preset',
                example: 'llm_match("is_release", title, summary)',
              },
            ],
            examples: [],
            llm: {
              default_abstract_preset: 'zh_brief',
              max_calls_per_article: 3,
              max_calls_per_user_per_hour: 120,
              presets: [
                {
                  name: 'zh_brief',
                  mode: 'text',
                  description: '三句话中文摘要',
                  is_default_abstract: true,
                  max_input_chars: 16000,
                },
              ],
            },
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/dsl/validate')) {
        return new Response(JSON.stringify({ valid: true, issues: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const user = userEvent.setup();
    renderWithProviders(<DslStudioPage />, ['/dsl']);

    // Docs panel is open by default showing built-in functions with 500-char truncate
    expect(await screen.findByText('表达式文档与 LLM 摘要指南')).toBeInTheDocument();
    expect(await screen.findByText('truncate(text, max_chars)')).toBeInTheDocument();
    expect(screen.getByText('truncate(plain_content, 500)')).toBeInTheDocument();
    expect(screen.getByText('llm_abstract(...text)')).toBeInTheDocument();

    // Switch to Variables & Constants tab
    await user.click(screen.getByRole('tab', { name: '变量与常量' }));
    expect(screen.getByText('常量与字面量')).toBeInTheDocument();
    expect(screen.getByText('true')).toBeInTheDocument();
    expect(screen.getByText('false')).toBeInTheDocument();
    expect(screen.getByText('null')).toBeInTheDocument();
    expect(screen.getByText('article.word_count')).toBeInTheDocument();
    expect(screen.getByText('feed.language')).toBeInTheDocument();

    // Switch to LLM Summary & Filtering tab and verify live server preset appears
    await user.click(screen.getByRole('tab', { name: 'LLM 摘要与过滤' }));
    expect(screen.getByText(/当前服务器已开启 LLM 能力/)).toBeInTheDocument();
    expect(screen.getByText('zh_brief')).toBeInTheDocument();
    expect(screen.getByText('三句话中文摘要')).toBeInTheDocument();

    // Expand advanced styling section and verify 500-char default & LLM summary shortcut
    await user.click(screen.getByRole('button', { name: /进阶：自定义群消息标题/ }));
    expect(screen.getByRole('button', { name: /\+ 截取前 500 字/ })).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /\+ LLM 自动生成摘要/ })).toBeInTheDocument();
  });

  it('shows unconfigured LLM hint when default_abstract_preset is default but presets list is empty', async () => {
    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input) => {
      const url = typeof input === 'string' ? input : input.toString();
      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/feeds')) {
        return new Response(JSON.stringify({ feeds: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/dsl/reference')) {
        return new Response(
          JSON.stringify({
            syntax: { operators: [], template_strings: '', method_syntax: '', short_circuit: '' },
            variables: { shortcuts: [], article: [], feed: [] },
            functions: [],
            examples: [],
            llm: {
              default_abstract_preset: 'default',
              max_calls_per_article: 3,
              max_calls_per_user_per_hour: 120,
              presets: [],
            },
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const user = userEvent.setup();
    renderWithProviders(<DslStudioPage />, ['/dsl']);

    await user.click(await screen.findByRole('button', { name: /进阶：自定义群消息标题/ }));
    expect(await screen.findByRole('button', { name: /LLM 摘要用法（未开启）/ })).toBeInTheDocument();

    await user.click(screen.getByRole('button', { name: /LLM 摘要用法（未开启）/ }));
    expect(await screen.findByText('当前服务器暂未配置 LLM 预设')).toBeInTheDocument();
    expect(screen.getByText(/战队管理 → LLM 摘要与过滤服务配置/)).toBeInTheDocument();
  });

  it('edits, saves, and tests LLM providers & presets directly in AdminPage', async () => {
    let savedPayload: Record<string, unknown> | null = null;
    let currentLlm = {
      source: 'default',
      default_abstract_preset: '',
      max_concurrent_requests: 8,
      max_calls_per_article: 3,
      max_calls_per_user_per_hour: 120,
      providers: [] as Record<string, unknown>[],
      presets: [] as Record<string, unknown>[],
    };

    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input, init) => {
      const url = typeof input === 'string' ? input : input.toString();
      const method = init?.method ?? 'GET';
      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/me')) {
        return new Response(
          JSON.stringify({
            user: {
              id: 1,
              issuer: 'https://sso.example.com',
              subject: 'admin',
              email: 'admin@ctf.test',
              display_name: 'Captain',
              avatar_url: '',
              role: 'admin',
              is_active: true,
              created_at: 1700000000,
              last_login_at: 1700000000,
            },
            csrf_token: 'admin-csrf',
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
        );
      }
      if (url.includes('/api/v1/admin/stats')) {
        return new Response(
          JSON.stringify({
            total_users: 2,
            active_users: 2,
            total_feeds: 1,
            enabled_feeds: 1,
            failing_feeds: 0,
            total_webhooks: 1,
            pending_deliveries: 0,
            failed_deliveries_24h: 0,
            succeeded_deliveries_24h: 3,
            llm_calls_24h: 0,
            llm_errors_24h: 0,
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/admin/users')) {
        return new Response(JSON.stringify({ users: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/admin/audit-logs')) {
        return new Response(JSON.stringify({ audit_logs: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/admin/llm/test') && method === 'POST') {
        return new Response(
          JSON.stringify({
            ok: true,
            preset: 'default',
            mode: 'text',
            output: '测试摘要输出：Rust 1.90 增量编译提速 22%。',
            latency_ms: 142,
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/admin/llm') && method === 'PUT') {
        const body = JSON.parse(String(init?.body ?? '{}')) as Record<string, unknown>;
        savedPayload = body;
        const providers = (body.providers as Record<string, unknown>[]).map((p) => ({
          name: p.name,
          protocol: p.protocol,
          base_url: p.base_url,
          has_api_key: Boolean(p.api_key),
          timeout_ms: p.timeout_ms,
          max_retries: p.max_retries,
          chat_prefer_max_completion_tokens: p.chat_prefer_max_completion_tokens,
          openrouter_extensions: p.openrouter_extensions,
          extra_headers: p.extra_headers,
        }));
        const presets = (body.presets as Record<string, unknown>[]).map((pr) => ({
          ...pr,
          is_default_abstract: pr.name === body.default_abstract_preset,
        }));
        currentLlm = {
          source: 'database',
          default_abstract_preset: String(body.default_abstract_preset ?? ''),
          max_concurrent_requests: Number(body.max_concurrent_requests ?? 8),
          max_calls_per_article: Number(body.max_calls_per_article ?? 3),
          max_calls_per_user_per_hour: Number(body.max_calls_per_user_per_hour ?? 120),
          providers,
          presets,
        };
        return new Response(JSON.stringify({ saved: true, llm: currentLlm }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/admin/llm') && method === 'GET') {
        return new Response(JSON.stringify(currentLlm), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const user = userEvent.setup();
    renderWithProviders(<AdminPage />, ['/admin']);

    // Empty state offers starter template button
    const templateBtn = await screen.findByRole('button', { name: /一键填入常用模板/ });
    await user.click(templateBtn);

    // Fill API key in the expanded starter provider
    const keyInput = await screen.findByPlaceholderText(/请输入 API Key/);
    await user.type(keyInput, 'sk-ui-test-key');

    // Save config
    await user.click(screen.getByRole('button', { name: /保存并生效/ }));

    expect(await screen.findByText('数据库持久化 · 热生效')).toBeInTheDocument();
    expect(savedPayload).not.toBeNull();
    const captured = savedPayload as unknown as { providers: { api_key: string }[] };
    expect(captured.providers[0].api_key).toBe('sk-ui-test-key');
    expect(screen.getByText('密钥已加密保存')).toBeInTheDocument();

    // Open inline live test panel on the saved default preset and run a test
    const testBtns = screen.getAllByRole('button', { name: /^测试$/ });
    await user.click(testBtns[0]);
    await user.click(screen.getByRole('button', { name: /发送测试请求/ }));
    expect(await screen.findByText(/测试摘要输出：Rust 1.90/)).toBeInTheDocument();
    expect(screen.getByText(/调用成功 · 142ms/)).toBeInTheDocument();
  });

  it('logs out from /feeds and stays on /login without bouncing back to /feeds', async () => {
    let loggedIn = true;
    let feedsRequestsAfterLogout = 0;
    let logoutCsrfHeader = '';

    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input, init) => {
      const url = typeof input === 'string' ? input : input.toString();
      const method = init?.method ?? 'GET';
      const headers = (init?.headers ?? {}) as Record<string, string>;

      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/auth/logout') && method === 'POST') {
        logoutCsrfHeader = headers['X-CSRF-Token'] ?? '';
        loggedIn = false;
        return new Response(
          JSON.stringify({ ok: true, end_session_url: 'https://sso.example.com/logout' }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (!loggedIn) {
        if (url.includes('/api/v1/feeds')) feedsRequestsAfterLogout += 1;
        return new Response(
          JSON.stringify({ error: { code: 'unauthorized', message: 'authentication required' } }),
          { status: 401, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/me')) {
        return new Response(
          JSON.stringify({
            user: {
              id: 1,
              issuer: 'https://sso.example.com',
              subject: 'alice',
              email: 'alice@ctf.test',
              display_name: 'Alice',
              avatar_url: '',
              role: 'user',
              is_active: true,
              created_at: 1700000000,
              last_login_at: 1700000000,
            },
            csrf_token: 'csrf-logout-test',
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
        );
      }
      if (url.includes('/api/v1/channels')) {
        return new Response(JSON.stringify({ channels: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/feeds')) {
        return new Response(
          JSON.stringify({
            feeds: [
              {
                id: 10,
                webhook_id: null,
                name: 'Alice 的安全笔记',
                feed_url: 'https://alice.example.com/atom.xml',
                site_url: 'https://alice.example.com',
                interval_seconds: 1800,
                is_enabled: true,
                skip_initial_items: true,
                notify_on_update: false,
                filter_expr: '',
                title_expr: '',
                description_expr: '',
                is_seeded: true,
                next_fetch_at: 1700001800,
                last_fetch_at: 1700000000,
                last_success_at: 1700000000,
                last_error: '',
                consecutive_failures: 0,
                created_at: 1700000000,
                updated_at: 1700000000,
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const TestProtectedRoute: React.FC<{ children: React.ReactNode }> = ({ children }) => {
      const { isAuthenticated, isLoading } = useAuth();
      if (isLoading) return <div>loading</div>;
      if (!isAuthenticated) return <Navigate to="/login" replace />;
      return <>{children}</>;
    };

    const user = userEvent.setup();
    renderWithProviders(
      <Routes>
        <Route path="/login" element={<LoginPage />} />
        <Route
          path="/"
          element={
            <TestProtectedRoute>
              <AppShell />
            </TestProtectedRoute>
          }
        >
          <Route path="feeds" element={<FeedsPage />} />
        </Route>
      </Routes>,
      ['/feeds'],
    );

    expect(await screen.findByText('Alice 的安全笔记')).toBeInTheDocument();

    await user.click(screen.getByRole('button', { name: '用户菜单' }));
    await user.click(screen.getByRole('button', { name: /退出登录/ }));

    expect(await screen.findByText('人，猫想看你的 blog。')).toBeInTheDocument();
    expect(screen.queryByText('Alice 的安全笔记')).not.toBeInTheDocument();
    expect(logoutCsrfHeader).toBe('csrf-logout-test');
    expect(getCsrfToken()).toBe('');
    expect(feedsRequestsAfterLogout).toBe(0);
  });

  it('lets an admin manage their own blogs on FeedsPage and inspect all users and admins blogs & rules', async () => {
    const ownFeeds = [
      {
        id: 101,
        webhook_id: 2,
        name: 'Captain 的内核笔记',
        feed_url: 'https://captain.ctf.test/rss.xml',
        site_url: 'https://captain.ctf.test',
        interval_seconds: 1800,
        is_enabled: true,
        skip_initial_items: true,
        notify_on_update: false,
        filter_expr: 'has_tag("kernel")',
        title_expr: '`[Kernel] ${title}`',
        description_expr: '',
        is_seeded: true,
        next_fetch_at: 1700001800,
        last_fetch_at: 1700000000,
        last_success_at: 1700000000,
        last_error: '',
        consecutive_failures: 0,
        created_at: 1700000000,
        updated_at: 1700000000,
      },
    ];

    const teamFeeds = [
      {
        ...ownFeeds[0],
        user_id: 1,
        owner: {
          id: 1,
          display_name: 'Captain',
          email: 'captain@ctf.test',
          subject: 'admin1',
          avatar_url: '',
          role: 'admin',
          is_active: true,
        },
        channel_name: '战队推送群',
        is_shared_channel: true,
      },
      {
        id: 102,
        user_id: 2,
        webhook_id: 2,
        name: 'Alice 的 Web 笔记',
        feed_url: 'https://alice.ctf.test/atom.xml',
        site_url: 'https://alice.ctf.test',
        interval_seconds: 900,
        is_enabled: true,
        skip_initial_items: true,
        notify_on_update: false,
        filter_expr: 'not has_tag("生活")',
        title_expr: '`[Web] ${title}`',
        description_expr: 'truncate(plain_content, 500)',
        is_seeded: true,
        next_fetch_at: 1700001800,
        last_fetch_at: 1700000000,
        last_success_at: 1700000000,
        last_error: '',
        consecutive_failures: 0,
        created_at: 1700000000,
        updated_at: 1700000000,
        owner: {
          id: 2,
          display_name: 'Alice',
          email: 'alice@ctf.test',
          subject: 'alice',
          avatar_url: '',
          role: 'user',
          is_active: true,
        },
        channel_name: '战队推送群',
        is_shared_channel: true,
      },
      {
        id: 103,
        user_id: 3,
        webhook_id: null,
        name: 'Vice 的密码学博客',
        feed_url: 'https://vice.ctf.test/feed.xml',
        site_url: 'https://vice.ctf.test',
        interval_seconds: 3600,
        is_enabled: true,
        skip_initial_items: true,
        notify_on_update: false,
        filter_expr: 'icontains(title, "lattice")',
        title_expr: '',
        description_expr: '',
        is_seeded: true,
        next_fetch_at: 1700003600,
        last_fetch_at: 1700000000,
        last_success_at: 1700000000,
        last_error: '',
        consecutive_failures: 0,
        created_at: 1700000000,
        updated_at: 1700000000,
        owner: {
          id: 3,
          display_name: 'Vice',
          email: 'vice@ctf.test',
          subject: 'admin2',
          avatar_url: '',
          role: 'admin',
          is_active: true,
        },
        channel_name: '',
        is_shared_channel: false,
      },
    ];

    let createdOwnFeedPayload: Record<string, unknown> | null = null;

    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input, init) => {
      const url = typeof input === 'string' ? input : input.toString();
      const method = init?.method ?? 'GET';
      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/me')) {
        return new Response(
          JSON.stringify({
            user: {
              id: 1,
              issuer: 'https://sso.example.com',
              subject: 'admin1',
              email: 'captain@ctf.test',
              display_name: 'Captain',
              avatar_url: '',
              role: 'admin',
              is_active: true,
              created_at: 1700000000,
              last_login_at: 1700000000,
            },
            csrf_token: 'admin-csrf',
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
        );
      }
      if (url.includes('/api/v1/channels')) {
        return new Response(
          JSON.stringify({
            channels: [{ id: 2, name: '战队推送群', is_default: true, is_enabled: true }],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/admin/users')) {
        return new Response(
          JSON.stringify({
            users: [
              {
                id: 1,
                issuer: 'https://sso.example.com',
                subject: 'admin1',
                email: 'captain@ctf.test',
                display_name: 'Captain',
                avatar_url: '',
                role: 'admin',
                is_active: true,
                created_at: 1700000000,
                last_login_at: 1700000000,
                feed_count: 1,
                webhook_count: 1,
                delivery_count: 0,
                llm_calls_24h: 0,
              },
              {
                id: 2,
                issuer: 'https://sso.example.com',
                subject: 'alice',
                email: 'alice@ctf.test',
                display_name: 'Alice',
                avatar_url: '',
                role: 'user',
                is_active: true,
                created_at: 1700000000,
                last_login_at: 1700000000,
                feed_count: 1,
                webhook_count: 0,
                delivery_count: 0,
                llm_calls_24h: 0,
              },
              {
                id: 3,
                issuer: 'https://sso.example.com',
                subject: 'admin2',
                email: 'vice@ctf.test',
                display_name: 'Vice',
                avatar_url: '',
                role: 'admin',
                is_active: true,
                created_at: 1700000000,
                last_login_at: 1700000000,
                feed_count: 1,
                webhook_count: 0,
                delivery_count: 0,
                llm_calls_24h: 0,
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/admin/feeds/102/articles')) {
        return new Response(
          JSON.stringify({
            articles: [
              {
                id: 501,
                feed_id: 102,
                identity_key: 'ssrf-1',
                article_url: 'https://alice.ctf.test/posts/ssrf',
                raw_title: 'SSRF Bypass',
                published_at: 1700000000,
                matched: true,
                rendered_title: '[Web] SSRF Bypass',
                rendered_description: 'Summary of SSRF bypass',
                eval_error: '',
                first_seen_at: 1700000000,
                last_seen_at: 1700000000,
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/admin/feeds')) {
        const parsed = new URL(url, 'http://localhost');
        const uid = parsed.searchParams.get('user_id');
        const filtered = uid ? teamFeeds.filter((f) => String(f.user_id) === uid) : teamFeeds;
        return new Response(JSON.stringify({ feeds: filtered }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/feeds') && method === 'POST') {
        const body = JSON.parse(String(init?.body ?? '{}')) as Record<string, unknown>;
        createdOwnFeedPayload = body;
        const created = {
          ...ownFeeds[0],
          id: 104,
          name: String(body.name ?? ''),
          feed_url: String(body.feed_url ?? ''),
        };
        ownFeeds.push(created);
        return new Response(JSON.stringify({ feed: created, dsl_warnings: [] }), {
          status: 201,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/feeds')) {
        return new Response(JSON.stringify({ feeds: ownFeeds }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const user = userEvent.setup();
    renderWithProviders(<FeedsPage />, ['/feeds']);

    // Default tab is admin's own blogs ("我的博客") — does NOT mix other users' blogs
    expect(await screen.findByText('Captain 的内核笔记')).toBeInTheDocument();
    expect(screen.queryByText('Alice 的 Web 笔记')).not.toBeInTheDocument();

    // Admin can add their own blog directly from FeedsPage
    await user.click(screen.getByRole('button', { name: /直接填写 RSS/ }));
    await user.type(screen.getByPlaceholderText(/Alice 的 CTF 笔记/), 'Captain 的第二博客');
    await user.type(
      screen.getByPlaceholderText(/atom\.xml/),
      'https://captain2.ctf.test/atom.xml',
    );
    await user.click(screen.getByRole('button', { name: /保存博客/ }));
    expect(await screen.findByText('Captain 的第二博客')).toBeInTheDocument();
    expect(createdOwnFeedPayload).not.toBeNull();

    // Switch to "全队博客与规则" tab -> shows regular users AND other admins AND self with their rules
    await user.click(screen.getByRole('tab', { name: /全队博客与规则/ }));
    expect(await screen.findByText('Alice 的 Web 笔记')).toBeInTheDocument();
    expect(screen.getByText('Vice 的密码学博客')).toBeInTheDocument();
    expect(screen.getByText('not has_tag("生活")')).toBeInTheDocument();
    expect(screen.getByText('`[Web] ${title}`')).toBeInTheDocument();
    expect(screen.getByText('truncate(plain_content, 500)')).toBeInTheDocument();
    expect(screen.getByText('icontains(title, "lattice")')).toBeInTheDocument();

    // Filter by another admin (Vice)
    await user.selectOptions(screen.getByLabelText('按添加者筛选博客'), '3');
    expect(await screen.findByText('Vice 的密码学博客')).toBeInTheDocument();
    expect(screen.queryByText('Alice 的 Web 笔记')).not.toBeInTheDocument();

    // Reset filter and inspect Alice's synced articles
    await user.click(screen.getByRole('button', { name: /查看全部成员/ }));
    expect(await screen.findByText('Alice 的 Web 笔记')).toBeInTheDocument();
    const articleButtons = screen.getAllByRole('button', { name: /查看文章/ });
    await user.click(articleButtons[1]);
    expect(await screen.findByText('[Web] SSRF Bypass')).toBeInTheDocument();
  });

  it('filters AdminPage all-team blogs & rules when clicking 查看博客 from member roster', async () => {
    const teamFeeds = [
      {
        id: 201,
        user_id: 2,
        webhook_id: 2,
        name: 'Alice 的安全博客',
        feed_url: 'https://alice.ctf.test/atom.xml',
        site_url: 'https://alice.ctf.test',
        interval_seconds: 900,
        is_enabled: true,
        skip_initial_items: true,
        notify_on_update: false,
        filter_expr: 'has_tag("ctf")',
        title_expr: '',
        description_expr: 'truncate(plain_content, 500)',
        is_seeded: true,
        next_fetch_at: 1700001800,
        last_fetch_at: 1700000000,
        last_success_at: 1700000000,
        last_error: '',
        consecutive_failures: 0,
        created_at: 1700000000,
        updated_at: 1700000000,
        owner: {
          id: 2,
          display_name: 'Alice',
          email: 'alice@ctf.test',
          subject: 'alice',
          avatar_url: '',
          role: 'user',
          is_active: true,
        },
        channel_name: '战队主群',
        is_shared_channel: true,
      },
      {
        id: 202,
        user_id: 1,
        webhook_id: 2,
        name: 'Captain 的个人博客',
        feed_url: 'https://captain.ctf.test/rss.xml',
        site_url: 'https://captain.ctf.test',
        interval_seconds: 1800,
        is_enabled: true,
        skip_initial_items: true,
        notify_on_update: false,
        filter_expr: 'has_tag("pwn")',
        title_expr: '',
        description_expr: '',
        is_seeded: true,
        next_fetch_at: 1700001800,
        last_fetch_at: 1700000000,
        last_success_at: 1700000000,
        last_error: '',
        consecutive_failures: 0,
        created_at: 1700000000,
        updated_at: 1700000000,
        owner: {
          id: 1,
          display_name: 'Captain',
          email: 'captain@ctf.test',
          subject: 'admin1',
          avatar_url: '',
          role: 'admin',
          is_active: true,
        },
        channel_name: '战队主群',
        is_shared_channel: true,
      },
    ];

    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input) => {
      const url = typeof input === 'string' ? input : input.toString();
      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/me')) {
        return new Response(
          JSON.stringify({
            user: {
              id: 1,
              issuer: 'https://sso.example.com',
              subject: 'admin1',
              email: 'captain@ctf.test',
              display_name: 'Captain',
              avatar_url: '',
              role: 'admin',
              is_active: true,
              created_at: 1700000000,
              last_login_at: 1700000000,
            },
            csrf_token: 'admin-csrf',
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
        );
      }
      if (url.includes('/api/v1/admin/stats')) {
        return new Response(
          JSON.stringify({
            total_users: 2,
            active_users: 2,
            total_feeds: 2,
            enabled_feeds: 2,
            failing_feeds: 0,
            total_webhooks: 1,
            pending_deliveries: 0,
            failed_deliveries_24h: 0,
            succeeded_deliveries_24h: 0,
            llm_calls_24h: 0,
            llm_errors_24h: 0,
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/admin/users')) {
        return new Response(
          JSON.stringify({
            users: [
              {
                id: 1,
                issuer: 'https://sso.example.com',
                subject: 'admin1',
                email: 'captain@ctf.test',
                display_name: 'Captain',
                avatar_url: '',
                role: 'admin',
                is_active: true,
                created_at: 1700000000,
                last_login_at: 1700000000,
                feed_count: 1,
                webhook_count: 1,
                delivery_count: 0,
                llm_calls_24h: 0,
              },
              {
                id: 2,
                issuer: 'https://sso.example.com',
                subject: 'alice',
                email: 'alice@ctf.test',
                display_name: 'Alice',
                avatar_url: '',
                role: 'user',
                is_active: true,
                created_at: 1700000000,
                last_login_at: 1700000000,
                feed_count: 1,
                webhook_count: 0,
                delivery_count: 0,
                llm_calls_24h: 0,
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/admin/feeds')) {
        const parsed = new URL(url, 'http://localhost');
        const uid = parsed.searchParams.get('user_id');
        const filtered = uid ? teamFeeds.filter((f) => String(f.user_id) === uid) : teamFeeds;
        return new Response(JSON.stringify({ feeds: filtered }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/admin/llm')) {
        return new Response(
          JSON.stringify({
            source: 'default',
            default_abstract_preset: '',
            max_concurrent_requests: 8,
            max_calls_per_article: 3,
            max_calls_per_user_per_hour: 120,
            providers: [],
            presets: [],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/admin/audit-logs')) {
        return new Response(JSON.stringify({ audit_logs: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const user = userEvent.setup();
    renderWithProviders(<AdminPage />, ['/admin']);

    // Initially shows both Captain's (admin) and Alice's (user) blogs & rules
    expect(await screen.findByText('Alice 的安全博客')).toBeInTheDocument();
    expect(screen.getByText('Captain 的个人博客')).toBeInTheDocument();
    expect(screen.getByText('has_tag("ctf")')).toBeInTheDocument();
    expect(screen.getByText('has_tag("pwn")')).toBeInTheDocument();

    // Click "查看博客" on Alice's row (second user in roster)
    const viewButtons = screen.getAllByRole('button', { name: /查看博客/ });
    await user.click(viewButtons[1]);

    expect(await screen.findByText('当前仅看：Alice')).toBeInTheDocument();
    expect(screen.getByText('Alice 的安全博客')).toBeInTheDocument();
    expect(screen.queryByText('Captain 的个人博客')).not.toBeInTheDocument();
  });

  it('supports skip-push preset in FeedsPage modal and displays custom_attributes badges on synced articles', async () => {
    let createdPayload: Record<string, unknown> | null = null;
    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input, init) => {
      const url = typeof input === 'string' ? input : input.toString();
      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/me')) {
        return new Response(
          JSON.stringify({
            user: {
              id: 2,
              issuer: 'https://sso.example.com',
              subject: 'alice',
              email: 'alice@ctf.test',
              display_name: 'Alice',
              avatar_url: '',
              role: 'user',
              is_active: true,
              created_at: 1700000000,
              last_login_at: 1700000000,
            },
            csrf_token: 'alice-csrf',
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
        );
      }
      if (url.includes('/api/v1/channels')) {
        return new Response(
          JSON.stringify({
            channels: [{ id: 1, name: '战队交流群', is_default: true, is_enabled: true }],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/feeds/10/articles')) {
        return new Response(
          JSON.stringify({
            articles: [
              {
                id: 101,
                feed_id: 10,
                identity_key: 'skip-1',
                article_url: 'https://alice.blog/diary',
                raw_title: '周末随记',
                published_at: 1700001000,
                matched: false,
                rendered_title: '',
                rendered_description: '',
                eval_error: '',
                custom_attributes: { 'rsscat:skip-push': 'true', 'rsscat:topic': 'life' },
                first_seen_at: 1700001000,
                last_seen_at: 1700001000,
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/feeds') && init?.method === 'POST') {
        createdPayload = JSON.parse(String(init.body));
        return new Response(
          JSON.stringify({
            feed: {
              id: 11,
              webhook_id: 1,
              name: String(createdPayload?.name ?? ''),
              feed_url: String(createdPayload?.feed_url ?? ''),
              site_url: '',
              interval_seconds: 900,
              is_enabled: true,
              skip_initial_items: true,
              notify_on_update: false,
              filter_expr: String(createdPayload?.filter_expr ?? ''),
              title_expr: '',
              description_expr: '',
              custom_namespaces: {},
              is_seeded: false,
              next_fetch_at: 1700002000,
              last_fetch_at: null,
              last_success_at: null,
              last_error: '',
              consecutive_failures: 0,
              created_at: 1700000000,
              updated_at: 1700000000,
            },
            dsl_warnings: [],
          }),
          { status: 201, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/feeds')) {
        return new Response(
          JSON.stringify({
            feeds: [
              {
                id: 10,
                webhook_id: 1,
                name: 'Alice NS Blog',
                feed_url: 'https://alice.blog/atom.xml',
                site_url: 'https://alice.blog',
                interval_seconds: 900,
                is_enabled: true,
                skip_initial_items: true,
                notify_on_update: false,
                filter_expr: 'not attr_bool("skip-push")',
                title_expr: '',
                description_expr: '',
                custom_namespaces: { rsscat: 'https://rsscat.buptmerak.cn/ns' },
                is_seeded: true,
                next_fetch_at: 1700002000,
                last_fetch_at: 1700001000,
                last_success_at: 1700001000,
                last_error: '',
                consecutive_failures: 0,
                created_at: 1700000000,
                updated_at: 1700000000,
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const user = userEvent.setup();
    renderWithProviders(<FeedsPage />, ['/feeds']);

    expect(await screen.findByText('Alice NS Blog')).toBeInTheDocument();
    expect(screen.getByText('已启用 skip-push 标记跳过')).toBeInTheDocument();

    // Open synced articles modal and confirm custom_attributes badge
    await user.click(screen.getByRole('button', { name: '文章' }));
    expect(await screen.findByText('周末随记')).toBeInTheDocument();
    expect(screen.getByText('rsscat:skip-push: true')).toBeInTheDocument();
    expect(screen.getByText('rsscat:topic: life')).toBeInTheDocument();
    await user.keyboard('{Escape}');

    // Open create modal, select skip-push preset, and submit
    await user.click(screen.getByRole('button', { name: /直接填写 RSS/ }));
    await user.type(screen.getByPlaceholderText('例如：Alice 的 CTF 笔记'), 'NS Test Blog');
    await user.type(
      screen.getByPlaceholderText('https://yourname.github.io/atom.xml'),
      'https://alice.blog/ns.xml',
    );
    await user.click(screen.getByRole('button', { name: '识别 skip-push 标记跳过' }));
    await user.click(screen.getByRole('button', { name: '保存博客' }));

    expect(createdPayload).not.toBeNull();
    expect(createdPayload?.['filter_expr']).toBe('not attr_bool("skip-push")');
  });

  it('sends article.attrs on skip-push sample preview and switches to custom_ns docs tab in DslStudioPage', async () => {
    let previewBody: Record<string, unknown> | null = null;
    vi.spyOn(globalThis, 'fetch').mockImplementation(async (input, init) => {
      const url = typeof input === 'string' ? input : input.toString();
      if (url.includes('/mascot/manifest.json')) return new Response('', { status: 404 });
      if (url.includes('/api/v1/me')) {
        return new Response(
          JSON.stringify({
            user: {
              id: 2,
              issuer: 'https://sso.example.com',
              subject: 'alice',
              email: 'alice@ctf.test',
              display_name: 'Alice',
              avatar_url: '',
              role: 'user',
              is_active: true,
              created_at: 1700000000,
              last_login_at: 1700000000,
            },
            csrf_token: 'alice-csrf',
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
        );
      }
      if (url.includes('/api/v1/feeds')) {
        return new Response(JSON.stringify({ feeds: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/dsl/reference')) {
        return new Response(
          JSON.stringify({
            syntax: {
              operators: [],
              template_strings: '',
              method_syntax: '',
              short_circuit: '',
            },
            variables: { shortcuts: ['title', 'attrs'], article: ['article.attrs'], feed: ['feed.attrs'] },
            functions: [
              {
                name: 'attr_bool',
                signature: 'attr_bool(name) / attr_bool(ns, name)',
                description: '',
                example: 'not attr_bool("skip-push")',
              },
            ],
            examples: [],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      if (url.includes('/api/v1/dsl/validate')) {
        return new Response(JSON.stringify({ valid: true, issues: [] }), {
          status: 200,
          headers: { 'content-type': 'application/json' },
        });
      }
      if (url.includes('/api/v1/dsl/preview') && init?.method === 'POST') {
        previewBody = JSON.parse(String(init.body));
        return new Response(
          JSON.stringify({
            validation: { valid: true, issues: [] },
            dry_run_llm: true,
            results: [
              {
                article_title: '个人随手记（已标 skip-push）',
                article_link: 'https://blog.example.com/posts/sample',
                ok: true,
                matched: false,
                custom_attributes: { 'rsscat:skip-push': 'true' },
                detected_namespaces: { rsscat: 'https://rsscat.buptmerak.cn/ns' },
              },
            ],
          }),
          { status: 200, headers: { 'content-type': 'application/json' } },
        );
      }
      return new Response(JSON.stringify({}), {
        status: 200,
        headers: { 'content-type': 'application/json' },
      });
    });

    const user = userEvent.setup();
    renderWithProviders(<DslStudioPage />, ['/dsl']);

    // Click skip-push sample preset and run preview
    await user.click(await screen.findByRole('button', { name: '带 skip-push 示例' }));
    await user.click(screen.getByRole('button', { name: '预览效果' }));

    expect(previewBody).not.toBeNull();
    const article = (previewBody as Record<string, unknown> | null)?.['article'] as
      | Record<string, unknown>
      | undefined;
    expect(article?.['attrs']).toEqual({ 'rsscat:skip-push': 'true' });

    expect(await screen.findByText('已过滤，不推群')).toBeInTheDocument();
    expect(screen.getByText('xmlns:rsscat="https://rsscat.buptmerak.cn/ns"')).toBeInTheDocument();
    expect(screen.getByRole('button', { name: 'rsscat:skip-push="true"' })).toBeInTheDocument();

    // Switch to Custom NS docs tab
    await user.click(screen.getByRole('tab', { name: '自定义 NS 与属性' }));
    expect(await screen.findByText('Atom 1.0 属性写法（推荐）')).toBeInTheDocument();
    expect(screen.getByText('RSS 2.0 属性或扩展子元素写法')).toBeInTheDocument();
  });
});
