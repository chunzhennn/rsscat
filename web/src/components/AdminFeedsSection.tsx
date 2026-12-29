import React, { useMemo, useState } from 'react';
import { Link } from 'react-router-dom';
import { useQuery } from '@tanstack/react-query';
import {
  AlertCircle,
  BookMarked,
  BookOpen,
  Clock,
  Code2,
  ExternalLink,
  Filter,
  MessageSquare,
  Plus,
  RefreshCw,
  Search,
  User as UserIcon,
  X,
} from 'lucide-react';
import { api } from '@/api/client';
import type { AdminFeed, UserAdminSummary } from '@/api/types';
import { useAuth } from '@/auth/AuthContext';
import { ComicButton, ComicModal, StampBadge } from '@/components/ui';
import { matchFilterPreset } from '@/lib/filterPresets';
import { extractDomain, formatEpoch, formatInterval, formatRelativeEpoch } from '@/lib/format';

interface AdminFeedsSectionProps {
  id?: string;
  users?: UserAdminSummary[];
  selectedUserId?: number | null;
  onSelectUserId?: (userId: number | null) => void;
  onAddOwnBlog?: () => void;
  onManageOwnBlog?: () => void;
}

type QuickFilter = 'all' | 'with_rules' | 'failing';

function getFilterBadgeLabel(filterExpr: string): { label: string; hasFilter: boolean } {
  const hasFilter = filterExpr.trim().length > 0;
  const presetId = matchFilterPreset(filterExpr);
  if (presetId === 'skip_push') return { label: '已启用 skip-push 标记跳过', hasFilter };
  if (presetId === 'no_life') return { label: '已过滤生活日常', hasFilter };
  if (presetId === 'ctf_only') return { label: '仅推 CTF / Writeup', hasFilter };
  if (presetId === 'exclude_diary') return { label: '已排除随笔总结', hasFilter };
  if (hasFilter) return { label: '自定义过滤规则', hasFilter };
  return { label: '全部文章推送', hasFilter: false };
}

export const AdminFeedsSection: React.FC<AdminFeedsSectionProps> = ({
  id,
  users: propUsers,
  selectedUserId: controlledUserId,
  onSelectUserId,
  onAddOwnBlog,
  onManageOwnBlog,
}) => {
  const { user: currentUser } = useAuth();
  const [internalUserId, setInternalUserId] = useState<number | null>(null);
  const [searchQ, setSearchQ] = useState('');
  const [quickFilter, setQuickFilter] = useState<QuickFilter>('all');
  const [articlesFeed, setArticlesFeed] = useState<AdminFeed | null>(null);

  const activeUserId = controlledUserId !== undefined ? controlledUserId : internalUserId;
  const setActiveUserId = (next: number | null) => {
    if (onSelectUserId) {
      onSelectUserId(next);
    } else {
      setInternalUserId(next);
    }
  };

  const usersQuery = useQuery({
    queryKey: ['admin-users', ''],
    queryFn: () => api.adminListUsers('', 200, 0),
    enabled: propUsers === undefined,
  });

  const users = propUsers ?? usersQuery.data?.users ?? [];

  const feedsQuery = useQuery({
    queryKey: ['admin-feeds', activeUserId, searchQ.trim()],
    queryFn: () =>
      api.adminListFeeds({
        user_id: activeUserId ?? undefined,
        q: searchQ.trim() || undefined,
        limit: 200,
        offset: 0,
      }),
  });

  const articlesQuery = useQuery({
    queryKey: ['admin-feed-articles', articlesFeed?.id],
    queryFn: () => api.adminListFeedArticles(articlesFeed!.id, 50, 0),
    enabled: Boolean(articlesFeed),
  });

  const allFeeds = feedsQuery.data?.feeds ?? [];

  const visibleFeeds = useMemo(() => {
    return allFeeds.filter((f) => {
      if (quickFilter === 'with_rules') {
        return Boolean(
          f.filter_expr.trim() || f.title_expr.trim() || f.description_expr.trim(),
        );
      }
      if (quickFilter === 'failing') {
        return f.consecutive_failures > 0 || Boolean(f.last_error.trim());
      }
      return true;
    });
  }, [allFeeds, quickFilter]);

  const ownerOptions = useMemo(() => {
    if (users.length > 0) {
      return users.map((u) => ({
        id: u.id,
        display_name: u.display_name || u.email || u.subject || `用户 #${u.id}`,
        role: u.role,
        feed_count: u.feed_count,
      }));
    }
    const seen = new Map<
      number,
      { id: number; display_name: string; role: AdminFeed['owner']['role']; feed_count: number }
    >();
    for (const f of allFeeds) {
      const existing = seen.get(f.user_id);
      if (existing) {
        existing.feed_count += 1;
      } else {
        seen.set(f.user_id, {
          id: f.user_id,
          display_name:
            f.owner.display_name || f.owner.email || f.owner.subject || `用户 #${f.user_id}`,
          role: f.owner.role,
          feed_count: 1,
        });
      }
    }
    return Array.from(seen.values());
  }, [users, allFeeds]);

  const selectedOwnerName = useMemo(() => {
    if (activeUserId === null) return null;
    const found = ownerOptions.find((u) => u.id === activeUserId);
    return found ? found.display_name : `用户 #${activeUserId}`;
  }, [activeUserId, ownerOptions]);

  return (
    <section id={id} className="comic-card bg-paper p-5 space-y-4">
      <div className="flex flex-col md:flex-row md:items-start justify-between gap-3">
        <div>
          <h2 className="font-display font-bold text-lg text-cocoa flex items-center gap-2">
            <BookMarked className="w-5 h-5 text-adzuki" />
            <span>全队博客与规则总览（共 {visibleFeeds.length} 个）</span>
          </h2>
          <p className="text-xs text-latte mt-0.5">
            查看所有成员（包括管理员）登记的博客地址、推送通道以及过滤 / 标题 / 摘要规则；添加或修改自己的博客请前往「我的博客」。
          </p>
        </div>

        <div className="flex flex-wrap items-center gap-2 shrink-0">
          {onAddOwnBlog ? (
            <ComicButton variant="primary" size="sm" onClick={onAddOwnBlog}>
              <Plus className="w-3.5 h-3.5" />
              <span>登记我的博客</span>
            </ComicButton>
          ) : (
            <Link to="/feeds">
              <ComicButton variant="primary" size="sm">
                <Plus className="w-3.5 h-3.5" />
                <span>登记我的博客</span>
              </ComicButton>
            </Link>
          )}
          <ComicButton
            variant="secondary"
            size="sm"
            onClick={() => feedsQuery.refetch()}
            disabled={feedsQuery.isFetching}
          >
            <RefreshCw className={`w-3.5 h-3.5 ${feedsQuery.isFetching ? 'animate-spin' : ''}`} />
            <span>刷新</span>
          </ComicButton>
        </div>
      </div>

      {/* Filters bar */}
      <div className="flex flex-col lg:flex-row gap-2.5 lg:items-center justify-between">
        <div className="flex flex-col sm:flex-row gap-2 flex-1">
          <div className="relative flex-1">
            <Search className="w-4 h-4 text-latte absolute left-3 top-1/2 -translate-y-1/2" />
            <input
              value={searchQ}
              onChange={(e) => setSearchQ(e.target.value)}
              placeholder="搜索博客名称、RSS 地址、规则表达式或添加者…"
              aria-label="搜索全队博客与规则"
              className="comic-input w-full pl-9 text-xs"
            />
          </div>

          <select
            className="comic-input text-xs sm:w-60"
            value={activeUserId ?? ''}
            onChange={(e) => setActiveUserId(e.target.value ? Number(e.target.value) : null)}
            aria-label="按添加者筛选博客"
          >
            <option value="">全部成员（含管理员）</option>
            {ownerOptions.map((u) => (
              <option key={u.id} value={u.id}>
                {u.display_name}
                {u.id === currentUser?.id ? ' (你自己)' : ''}
                {u.role === 'admin' ? ' [管理员]' : ' [队员]'} · {u.feed_count} 博客
              </option>
            ))}
          </select>
        </div>

        <div className="flex flex-wrap items-center gap-1.5">
          {(
            [
              { id: 'all', label: '全部博客' },
              { id: 'with_rules', label: '已设自定义规则' },
              { id: 'failing', label: '抓取异常' },
            ] as const
          ).map((item) => (
            <button
              key={item.id}
              type="button"
              onClick={() => setQuickFilter(item.id)}
              className={`px-3 py-1 rounded-full text-xs border-2 cursor-pointer transition-colors ${
                quickFilter === item.id
                  ? 'bg-butter-soft border-cocoa text-cocoa font-bold shadow-[1px_1px_0px_#4A352A]'
                  : 'bg-cream border-latte-light text-latte hover:text-cocoa'
              }`}
            >
              {item.label}
            </button>
          ))}
        </div>
      </div>

      {selectedOwnerName && (
        <div className="flex items-center gap-2 text-xs">
          <StampBadge tone="butter">
            <span>当前仅看：{selectedOwnerName}</span>
          </StampBadge>
          <button
            type="button"
            onClick={() => setActiveUserId(null)}
            className="inline-flex items-center gap-1 text-adzuki-dark hover:underline cursor-pointer font-semibold"
          >
            <X className="w-3.5 h-3.5" />
            <span>查看全部成员</span>
          </button>
        </div>
      )}

      {/* Feed list */}
      {feedsQuery.isLoading ? (
        <div className="space-y-3">
          {[1, 2].map((i) => (
            <div key={i} className="h-36 rounded-2xl border-2 border-latte-light/70 bg-warm/50 animate-pulse" />
          ))}
        </div>
      ) : feedsQuery.isError ? (
        <div className="rounded-xl bg-rain-soft border border-rain p-4 text-xs text-[#3B5978]">
          加载全队博客列表失败，请稍后重试。
        </div>
      ) : visibleFeeds.length === 0 ? (
        <div className="rounded-2xl border-2 border-dashed border-latte-light bg-cream/50 py-10 px-4 text-center space-y-2">
          <div className="font-display font-bold text-base text-cocoa">
            当前筛选条件下暂无博客
          </div>
          <p className="text-xs text-latte">
            {activeUserId !== null || searchQ.trim() || quickFilter !== 'all'
              ? '可以清空搜索词或切换为「全部成员」查看更多博客。'
              : '还没有任何成员登记博客，你也可以先点击右上角「登记我的博客」添加自己的博客。'}
          </p>
        </div>
      ) : (
        <div className="space-y-4">
          {visibleFeeds.map((feed) => {
            const isSelf = feed.user_id === currentUser?.id;
            const isFailing = feed.consecutive_failures > 0 || Boolean(feed.last_error.trim());
            const filterInfo = getFilterBadgeLabel(feed.filter_expr);
            const hasTitleRule = feed.title_expr.trim().length > 0;
            const hasDescRule = feed.description_expr.trim().length > 0;

            return (
              <article
                key={feed.id}
                className={`rounded-2xl border-2 border-cocoa p-4 space-y-3 shadow-[2px_2px_0px_#4A352A] ${
                  feed.is_enabled ? 'bg-cream/60' : 'bg-warm/65 opacity-85'
                }`}
              >
                {/* Top header: blog info + owner + status */}
                <div className="flex flex-col md:flex-row md:items-start justify-between gap-3">
                  <div className="space-y-1.5 min-w-0">
                    <div className="flex flex-wrap items-center gap-2">
                      <h3 className="font-display font-bold text-base text-cocoa truncate">
                        {feed.name}
                      </h3>
                      {!feed.is_enabled ? (
                        <StampBadge tone="warm">已暂停</StampBadge>
                      ) : isFailing ? (
                        <StampBadge tone="rain">抓取异常</StampBadge>
                      ) : (
                        <StampBadge tone="matcha">同步中</StampBadge>
                      )}
                      {feed.channel_name ? (
                        <StampBadge tone="adzuki">
                          <MessageSquare className="w-3 h-3" />
                          <span>{feed.channel_name}</span>
                        </StampBadge>
                      ) : feed.webhook_id ? (
                        <StampBadge tone="adzuki">
                          <MessageSquare className="w-3 h-3" />
                          <span>通道 #{feed.webhook_id}</span>
                        </StampBadge>
                      ) : (
                        <StampBadge tone="warm">暂不推送到群</StampBadge>
                      )}
                      <StampBadge tone="warm">
                        <Clock className="w-3 h-3" />
                        <span>{formatInterval(feed.interval_seconds)}</span>
                      </StampBadge>
                    </div>

                    <div className="flex flex-wrap items-center gap-x-3 gap-y-1 text-xs text-latte">
                      <a
                        href={feed.site_url || feed.feed_url}
                        target="_blank"
                        rel="noreferrer"
                        className="inline-flex items-center gap-1 font-mono hover:text-adzuki-dark break-all"
                      >
                        <span>{feed.feed_url}</span>
                        <ExternalLink className="w-3 h-3 shrink-0" />
                      </a>
                      {feed.site_url && feed.site_url !== feed.feed_url && (
                        <a
                          href={feed.site_url}
                          target="_blank"
                          rel="noreferrer"
                          className="inline-flex items-center gap-1 hover:text-cocoa"
                        >
                          <span>主页：{extractDomain(feed.site_url)}</span>
                          <ExternalLink className="w-3 h-3 shrink-0" />
                        </a>
                      )}
                    </div>
                  </div>

                  {/* Owner chip */}
                  <div className="flex items-center gap-2 rounded-xl border border-latte-light/90 bg-paper px-3 py-2 shrink-0">
                    {feed.owner.avatar_url ? (
                      <img
                        src={feed.owner.avatar_url}
                        alt={feed.owner.display_name || feed.owner.email}
                        className="w-7 h-7 rounded-full border border-cocoa object-cover"
                      />
                    ) : (
                      <div className="w-7 h-7 rounded-full border border-cocoa bg-adzuki-soft flex items-center justify-center">
                        <UserIcon className="w-3.5 h-3.5 text-adzuki-dark" />
                      </div>
                    )}
                    <div className="min-w-0 text-xs">
                      <div className="flex flex-wrap items-center gap-1.5">
                        <span className="font-bold text-cocoa">
                          {feed.owner.display_name || '(未命名)'}
                        </span>
                        {isSelf && <span className="text-adzuki font-semibold">(你自己)</span>}
                        <StampBadge tone={feed.owner.role === 'admin' ? 'butter' : 'warm'}>
                          {feed.owner.role === 'admin' ? '管理员' : '队员'}
                        </StampBadge>
                        {!feed.owner.is_active && <StampBadge tone="rain">已停用</StampBadge>}
                      </div>
                      <div className="text-[11px] text-latte font-mono truncate max-w-[220px]">
                        {feed.owner.email || feed.owner.subject}
                      </div>
                    </div>
                  </div>
                </div>

                {/* Rules block */}
                <div className="rounded-xl border border-latte-light/90 bg-paper p-3.5 space-y-2.5">
                  <div className="flex flex-wrap items-center justify-between gap-2">
                    <div className="text-xs font-bold text-cocoa flex items-center gap-1.5">
                      <Code2 className="w-3.5 h-3.5 text-adzuki-dark" />
                      <span>博客规则配置</span>
                    </div>
                    <div className="flex flex-wrap items-center gap-1.5">
                      <StampBadge tone={filterInfo.hasFilter ? 'butter' : 'warm'}>
                        <Filter className="w-3 h-3" />
                        <span>{filterInfo.label}</span>
                      </StampBadge>
                      {hasTitleRule && <StampBadge tone="butter">自定义标题</StampBadge>}
                      {hasDescRule && <StampBadge tone="butter">自定义摘要</StampBadge>}
                    </div>
                  </div>

                  <div className="grid grid-cols-1 lg:grid-cols-3 gap-2.5 text-xs">
                    <div className="space-y-1">
                      <div className="text-[11px] font-bold text-latte">过滤规则 (filter_expr)</div>
                      {feed.filter_expr.trim() ? (
                        <pre className="rounded-lg bg-cream/80 border border-latte-light/70 p-2 font-mono text-[11px] text-cocoa whitespace-pre-wrap break-all">
                          {feed.filter_expr}
                        </pre>
                      ) : (
                        <div className="rounded-lg bg-warm/50 border border-dashed border-latte-light/70 p-2 text-[11px] text-latte">
                          未设置（默认推送全部文章）
                        </div>
                      )}
                    </div>

                    <div className="space-y-1">
                      <div className="text-[11px] font-bold text-latte">标题规则 (title_expr)</div>
                      {hasTitleRule ? (
                        <pre className="rounded-lg bg-cream/80 border border-latte-light/70 p-2 font-mono text-[11px] text-cocoa whitespace-pre-wrap break-all">
                          {feed.title_expr}
                        </pre>
                      ) : (
                        <div className="rounded-lg bg-warm/50 border border-dashed border-latte-light/70 p-2 text-[11px] text-latte">
                          默认（使用文章原标题）
                        </div>
                      )}
                    </div>

                    <div className="space-y-1">
                      <div className="text-[11px] font-bold text-latte">
                        摘要规则 (description_expr)
                      </div>
                      {hasDescRule ? (
                        <pre className="rounded-lg bg-cream/80 border border-latte-light/70 p-2 font-mono text-[11px] text-cocoa whitespace-pre-wrap break-all">
                          {feed.description_expr}
                        </pre>
                      ) : (
                        <div className="rounded-lg bg-warm/50 border border-dashed border-latte-light/70 p-2 text-[11px] text-latte">
                          默认（自动截取正文）
                        </div>
                      )}
                    </div>
                  </div>
                </div>

                {/* Error details if failing */}
                {isFailing && (
                  <div className="rounded-xl bg-rain-soft border border-rain px-3 py-2 text-xs text-[#3B5978] flex items-start gap-2">
                    <AlertCircle className="w-4 h-4 shrink-0 mt-0.5" />
                    <div className="break-all">
                      连续失败 {feed.consecutive_failures} 次
                      {feed.last_error ? `：${feed.last_error}` : ''}
                    </div>
                  </div>
                )}

                {/* Footer meta & actions */}
                <div className="flex flex-wrap items-center justify-between gap-2 pt-1 text-[11px] text-latte">
                  <div className="flex flex-wrap items-center gap-x-4 gap-y-1">
                    <span>上次检查：{formatRelativeEpoch(feed.last_fetch_at)}</span>
                    <span>下次检查：{formatRelativeEpoch(feed.next_fetch_at)}</span>
                    <span>创建于：{formatEpoch(feed.created_at)}</span>
                    <span>{feed.skip_initial_items ? '跳过初始旧文' : '同步初始文章'}</span>
                    {feed.notify_on_update && <span>文章更新时再次推送</span>}
                  </div>

                  <div className="flex flex-wrap items-center gap-1.5">
                    <ComicButton
                      size="sm"
                      variant="secondary"
                      onClick={() => setArticlesFeed(feed)}
                    >
                      <BookOpen className="w-3.5 h-3.5" />
                      <span>查看文章</span>
                    </ComicButton>
                    {isSelf && (
                      <>
                        <Link to={`/dsl?feedId=${feed.id}`}>
                          <ComicButton size="sm" variant="butter">
                            <Filter className="w-3.5 h-3.5" />
                            <span>编辑我的规则</span>
                          </ComicButton>
                        </Link>
                        {onManageOwnBlog ? (
                          <ComicButton size="sm" variant="ghost" onClick={onManageOwnBlog}>
                            去我的博客
                          </ComicButton>
                        ) : (
                          <Link to="/feeds">
                            <ComicButton size="sm" variant="ghost">
                              去我的博客
                            </ComicButton>
                          </Link>
                        )}
                      </>
                    )}
                  </div>
                </div>
              </article>
            );
          })}
        </div>
      )}

      {/* Admin Synced Articles Modal */}
      <ComicModal
        open={Boolean(articlesFeed)}
        onOpenChange={(open) => !open && setArticlesFeed(null)}
        title={`已同步文章 · ${articlesFeed?.name ?? ''}`}
        subtitle={
          articlesFeed
            ? `添加者：${articlesFeed.owner.display_name || articlesFeed.owner.email} · 展示最近抓取记录与规则执行结果`
            : ''
        }
        maxWidthClass="max-w-3xl"
      >
        {articlesQuery.isLoading ? (
          <div className="py-10 text-center text-sm text-latte">正在加载文章记录…</div>
        ) : (articlesQuery.data?.articles ?? []).length === 0 ? (
          <div className="py-10 text-center text-sm text-latte">该博客暂无已同步文章记录。</div>
        ) : (
          <div className="space-y-3">
            {(articlesQuery.data?.articles ?? []).map((art) => (
              <div
                key={art.id}
                className="rounded-2xl border-2 border-cocoa bg-cream/60 p-4 space-y-2"
              >
                <div className="flex items-start justify-between gap-2">
                  <div className="min-w-0">
                    <a
                      href={art.article_url}
                      target="_blank"
                      rel="noreferrer"
                      className="font-bold text-sm text-cocoa hover:text-adzuki-dark inline-flex items-center gap-1"
                    >
                      <span>{art.rendered_title || art.raw_title || '(无标题)'}</span>
                      <ExternalLink className="w-3.5 h-3.5 shrink-0" />
                    </a>
                    {art.rendered_title && art.rendered_title !== art.raw_title && (
                      <div className="text-xs text-latte mt-0.5">原标题：{art.raw_title}</div>
                    )}
                    {art.custom_attributes && Object.keys(art.custom_attributes).length > 0 && (
                      <div className="flex flex-wrap gap-1 mt-1.5">
                        {Object.entries(art.custom_attributes).map(([k, v]) => (
                          <span
                            key={k}
                            className="inline-flex items-center px-2 py-0.5 rounded-full text-[10px] font-mono bg-butter-soft/80 border border-cocoa/40 text-cocoa"
                          >
                            {k}: {v}
                          </span>
                        ))}
                      </div>
                    )}
                  </div>
                  {art.eval_error ? (
                    <StampBadge tone="rain">规则异常</StampBadge>
                  ) : art.matched ? (
                    <StampBadge tone="matcha">已匹配推送</StampBadge>
                  ) : (
                    <StampBadge tone="warm">已跳过 / 旧文</StampBadge>
                  )}
                </div>

                {art.rendered_description && (
                  <p className="text-xs text-cocoa/90 whitespace-pre-wrap bg-paper rounded-xl p-2.5 border border-latte-light/70">
                    {art.rendered_description}
                  </p>
                )}

                {art.eval_error && (
                  <p className="text-xs font-mono text-[#3B5978] bg-rain-soft rounded-xl p-2.5 border border-rain break-all">
                    规则错误：{art.eval_error}
                  </p>
                )}

                <div className="text-[11px] text-latte flex justify-between">
                  <span>同步时间：{formatEpoch(art.first_seen_at)}</span>
                  {art.published_at && <span>发布时间：{formatEpoch(art.published_at)}</span>}
                </div>
              </div>
            ))}
          </div>
        )}
      </ComicModal>
    </section>
  );
};
