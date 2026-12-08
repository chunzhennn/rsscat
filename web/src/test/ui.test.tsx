import React from 'react';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { MemoryRouter } from 'react-router-dom';
import { QueryClient, QueryClientProvider } from '@tanstack/react-query';
import { MascotProvider } from '@/mascot/MascotContext';
import { FloatingMascot } from '@/mascot/FloatingMascot';
import { AuthProvider } from '@/auth/AuthContext';
import { LoginPage } from '@/pages/LoginPage';
import { FeedsPage } from '@/pages/FeedsPage';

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

    const input = screen.getByPlaceholderText(/粘贴你的博客主页或 RSS 地址/);
    await user.type(input, 'https://alice.ctf.blog');
    await user.click(screen.getByRole('button', { name: /自动识别博客/ }));
    expect(await screen.findByText('Alice CTF Writeups')).toBeInTheDocument();
  });
});
