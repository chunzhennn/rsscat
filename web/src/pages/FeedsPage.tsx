import React, { useEffect, useMemo, useRef, useState } from 'react';
import { Link } from 'react-router-dom';
import { useMutation, useQuery, useQueryClient } from '@tanstack/react-query';
import { motion } from 'motion/react';
import {
  AlertCircle,
  BookMarked,
  BookOpen,
  CheckCircle2,
  Clock,
  ExternalLink,
  Filter,
  MessageSquare,
  Plus,
  RefreshCw,
  Search,
  Settings2,
  Trash2,
  Users,
  Wand2,
} from 'lucide-react';
import { api, ApiError } from '@/api/client';
import type { DiscoveredFeed, Feed, FeedInput, PushChannel } from '@/api/types';
import { useAuth } from '@/auth/AuthContext';
import { AdminFeedsSection } from '@/components/AdminFeedsSection';
import {
  NamespaceMapEditor,
  nsMapToRows,
  nsRowsToMap,
  type NamespaceRow,
} from '@/components/NamespaceMapEditor';
import {
  ComicButton,
  ComicModal,
  PawPrintIcon,
  PawSwitch,
  StampBadge,
} from '@/components/ui';
import { CTF_FILTER_PRESETS, matchFilterPreset } from '@/lib/filterPresets';
import { extractDomain, formatEpoch, formatInterval, formatRelativeEpoch } from '@/lib/format';
import { AzukiCharacter } from '@/mascot/AzukiCharacter';
import { useMascot } from '@/mascot/MascotContext';

const TAPE_COLORS = [
  'rgba(214, 104, 110, 0.36)',
  'rgba(247, 208, 112, 0.50)',
  'rgba(94, 173, 122, 0.36)',
  'rgba(110, 143, 178, 0.38)',
];

const INTERVAL_PRESETS = [
  { label: '15 分钟', value: 900 },
  { label: '30 分钟', value: 1800 },
  { label: '1 小时', value: 3600 },
  { label: '6 小时', value: 21600 },
];

export const FeedsPage: React.FC = () => {
  const { user, limits } = useAuth();
  const { say, pack } = useMascot();
  const queryClient = useQueryClient();

  const [discoverUrl, setDiscoverUrl] = useState('');
  const [discovered, setDiscovered] = useState<DiscoveredFeed[]>([]);
  const [editorOpen, setEditorOpen] = useState(false);
  const [editingFeed, setEditingFeed] = useState<Feed | null>(null);
  const [articlesFeed, setArticlesFeed] = useState<Feed | null>(null);
  const [fetchingId, setFetchingId] = useState<number | null>(null);
  const [filterMode, setFilterMode] = useState<string>('all');
  const [channelTouched, setChannelTouched] = useState(false);
  const [nsRows, setNsRows] = useState<NamespaceRow[]>([]);
  const [viewMode, setViewMode] = useState<'mine' | 'team'>('mine');
  const hasGreetedRef = useRef(false);
  const isAdmin = user?.role === 'admin';

  const defaultInterval = limits?.default_poll_interval_seconds ?? 900;
  const minInterval = limits?.min_poll_interval_seconds ?? 60;
  const maxInterval = limits?.max_poll_interval_seconds ?? 86400;

  const [form, setForm] = useState<FeedInput>({
    name: '',
    feed_url: '',
    site_url: '',
    webhook_id: null,
    interval_seconds: defaultInterval,
    is_enabled: true,
    skip_initial_items: true,
    notify_on_update: false,
    filter_expr: '',
    title_expr: '',
    description_expr: '',
  });
  const [formError, setFormError] = useState('');

  const feedsQuery = useQuery({
    queryKey: ['feeds'],
    queryFn: () => api.listFeeds(),
  });

  const channelsQuery = useQuery({
    queryKey: ['channels'],
    queryFn: () => api.listChannels(),
  });

  const articlesQuery = useQuery({
    queryKey: ['feed-articles', articlesFeed?.id],
    queryFn: () => api.listFeedArticles(articlesFeed!.id, 50, 0),
    enabled: Boolean(articlesFeed),
  });

  const feeds = feedsQuery.data?.feeds ?? [];
  const channels = channelsQuery.data?.channels ?? [];
  const defaultChannel = useMemo(
    () => channels.find((c) => c.is_default) ?? channels[0] ?? null,
    [channels],
  );
  const channelMap = useMemo(() => {
    const m = new Map<number, PushChannel>();
    for (const ch of channels) m.set(ch.id, ch);
    return m;
  }, [channels]);

  useEffect(() => {
    if (feedsQuery.isLoading || hasGreetedRef.current) return;
    hasGreetedRef.current = true;
    if (feeds.length === 0) {
      say('empty', '人，还没登记你的博客呢！贴个网址上来，发新文猫就帮你推到群里~');
    } else {
      const failing = feeds.filter((f) => f.consecutive_failures > 0).length;
      if (failing > 0) {
        say('wet', `人，有 ${failing} 个博客最近没能正常拉到更新，帮猫检查一下地址吧。`);
      } else {
        say('idle', `猫正盯着你的 ${feeds.length} 个博客，发新文章马上发群里叫大家围观~`);
      }
    }
  }, [feedsQuery.isLoading, feeds, say]);

  useEffect(() => {
    if (editorOpen && !editingFeed && !channelTouched && form.webhook_id === null && defaultChannel) {
      setForm((prev) => ({ ...prev, webhook_id: defaultChannel.id }));
    }
  }, [editorOpen, editingFeed, channelTouched, form.webhook_id, defaultChannel]);

  const discoverMutation = useMutation({
    mutationFn: (url: string) => api.discoverFeeds(url),
    onMutate: () => {
      say('sniff', '闻一闻…小豆泥正在帮你找博客的订阅地址！');
    },
    onSuccess: (data) => {
      setDiscovered(data.feeds);
      if (data.feeds.length === 0) {
        say('empty', '没自动识别到 RSS，点旁边「直接填写」贴你的 rss.xml / atom.xml 就行！', 6000);
      } else {
        say('happy', `找到 ${data.feeds.length} 个博客订阅入口，点一下就能登记！`, 5000);
      }
    },
    onError: (err) => {
      const msg = err instanceof ApiError ? err.message : '暂时没能访问这个网址';
      say('wet', `没能识别这个博客：${msg}`, 6000);
    },
  });

  const saveMutation = useMutation({
    mutationFn: async (payload: { id?: number; data: FeedInput }) => {
      if (payload.id) {
        return api.updateFeed(payload.id, payload.data);
      }
      return api.createFeed(payload.data);
    },
    onSuccess: (res, vars) => {
      queryClient.invalidateQueries({ queryKey: ['feeds'] });
      queryClient.invalidateQueries({ queryKey: ['admin-feeds'] });
      setEditorOpen(false);
      setFormError('');
      say(
        'happy',
        vars.id
          ? `「${res.feed.name}」的设置已更新！`
          : `「${res.feed.name}」登记好啦！以后发新文章会自动推到群里~`,
        5000,
      );
    },
    onError: (err) => {
      const msg = err instanceof ApiError ? err.message : '保存失败';
      setFormError(msg);
      say('angry', `没保存成功：${msg}`, 6000);
    },
  });

  const deleteMutation = useMutation({
    mutationFn: (id: number) => api.deleteFeed(id),
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['feeds'] });
      queryClient.invalidateQueries({ queryKey: ['admin-feeds'] });
      say('idle', '好吧，猫不再帮你盯这个博客了。', 4000);
    },
    onError: (err) => {
      say('angry', err instanceof ApiError ? err.message : '移除失败', 5000);
    },
  });

  const fetchMutation = useMutation({
    mutationFn: (id: number) => api.fetchFeedNow(id, true),
    onMutate: (id) => {
      setFetchingId(id);
      say('sniff', '猫飞奔去看你有没有发新文章…');
    },
    onSuccess: (summary) => {
      queryClient.invalidateQueries({ queryKey: ['feeds'] });
      queryClient.invalidateQueries({ queryKey: ['deliveries'] });
      if (summary.error) {
        say('wet', `这次没能拉到博客内容：${summary.error}`, 6000);
      } else if (summary.not_modified) {
        say('idle', '刚看了一眼，还没有新文章呢，写好了猫再来搬运~', 5000);
      } else if (summary.seeded) {
        say('happy', `首次同步完成，记住了 ${summary.items_parsed} 篇旧文章，之后发新文就会自动推到群里啦！`, 6000);
      } else if (summary.items_new === 0) {
        say('idle', '检查过了，暂时还没有新的文章发布。', 5000);
      } else {
        say(
          'happy',
          `发现 ${summary.items_new} 篇新文章，其中 ${summary.deliveries_enqueued} 篇已加入群推送！`,
          6000,
        );
      }
    },
    onError: (err) => {
      say('wet', err instanceof ApiError ? err.message : '检查更新时出错了', 6000);
    },
    onSettled: () => setFetchingId(null),
  });

  const openCreateModal = (prefill?: Partial<FeedInput>) => {
    setEditingFeed(null);
    setFormError('');
    setFilterMode('all');
    setChannelTouched(false);
    setNsRows(nsMapToRows(prefill?.custom_namespaces));
    setForm({
      name: prefill?.name ?? '',
      feed_url: prefill?.feed_url ?? '',
      site_url: prefill?.site_url ?? '',
      webhook_id: defaultChannel?.id ?? null,
      interval_seconds: defaultInterval,
      is_enabled: true,
      skip_initial_items: true,
      notify_on_update: false,
      filter_expr: '',
      title_expr: '',
      description_expr: '',
      custom_namespaces: prefill?.custom_namespaces ?? {},
    });
    setEditorOpen(true);
  };

  const openEditModal = (feed: Feed) => {
    setEditingFeed(feed);
    setFormError('');
    setFilterMode(matchFilterPreset(feed.filter_expr));
    setChannelTouched(false);
    setNsRows(nsMapToRows(feed.custom_namespaces));
    setForm({
      name: feed.name,
      feed_url: feed.feed_url,
      site_url: feed.site_url,
      webhook_id: feed.webhook_id,
      interval_seconds: feed.interval_seconds,
      is_enabled: feed.is_enabled,
      skip_initial_items: feed.skip_initial_items,
      notify_on_update: feed.notify_on_update,
      filter_expr: feed.filter_expr,
      title_expr: feed.title_expr,
      description_expr: feed.description_expr,
      custom_namespaces: feed.custom_namespaces ?? {},
    });
    setEditorOpen(true);
  };

  const handleDiscoverSubmit = (e: React.FormEvent) => {
    e.preventDefault();
    const trimmed = discoverUrl.trim();
    if (!trimmed) return;
    discoverMutation.mutate(trimmed);
  };

  const handleSaveSubmit = (e: React.FormEvent) => {
    e.preventDefault();
    setFormError('');
    saveMutation.mutate({
      id: editingFeed?.id,
      data: {
        ...form,
        custom_namespaces: nsRowsToMap(nsRows),
      },
    });
  };

  const selectFilterPreset = (presetId: string) => {
    setFilterMode(presetId);
    const found = CTF_FILTER_PRESETS.find((p) => p.id === presetId);
    if (found) {
      setForm((prev) => ({ ...prev, filter_expr: found.filter_expr }));
    }
  };

  return (
    <div className="space-y-6">
      {isAdmin && (
        <div
          role="tablist"
          aria-label="博客视图切换"
          className="inline-flex items-center gap-1.5 p-1.5 rounded-2xl border-2 border-cocoa bg-paper shadow-[2px_2px_0px_#4A352A]"
        >
          <button
            type="button"
            role="tab"
            aria-selected={viewMode === 'mine'}
            onClick={() => setViewMode('mine')}
            className={`inline-flex items-center gap-1.5 px-4 py-1.5 rounded-xl text-xs sm:text-sm font-bold transition-colors cursor-pointer ${
              viewMode === 'mine'
                ? 'bg-adzuki-soft border-2 border-cocoa text-cocoa shadow-[1px_1px_0px_#4A352A]'
                : 'border-2 border-transparent text-latte hover:text-cocoa'
            }`}
          >
            <BookMarked className="w-4 h-4" />
            <span>我的博客（{feeds.length}）</span>
          </button>
          <button
            type="button"
            role="tab"
            aria-selected={viewMode === 'team'}
            onClick={() => setViewMode('team')}
            className={`inline-flex items-center gap-1.5 px-4 py-1.5 rounded-xl text-xs sm:text-sm font-bold transition-colors cursor-pointer ${
              viewMode === 'team'
                ? 'bg-butter border-2 border-cocoa text-cocoa shadow-[1px_1px_0px_#4A352A]'
                : 'border-2 border-transparent text-latte hover:text-cocoa'
            }`}
          >
            <Users className="w-4 h-4" />
            <span>全队博客与规则</span>
          </button>
        </div>
      )}

      {isAdmin && viewMode === 'team' ? (
        <AdminFeedsSection
          onAddOwnBlog={() => {
            setViewMode('mine');
            openCreateModal();
          }}
          onManageOwnBlog={() => setViewMode('mine')}
        />
      ) : (
        <>
          {/* Quick Add Blog Section */}
          <section className="comic-card bg-paper p-5 sm:p-6 space-y-4">
        <div className="flex flex-col sm:flex-row sm:items-start justify-between gap-3">
          <div>
            <h1 className="font-display font-bold text-2xl text-cocoa flex items-center gap-2">
              <PawPrintIcon className="w-6 h-6 text-adzuki" />
              <span>我的博客</span>
            </h1>
            <p className="text-xs sm:text-sm text-latte mt-0.5">
              登记你自己的博客地址，以后发了新 Writeup 或学习笔记会自动推送到战队群聊，方便大家一起交流。
            </p>
          </div>
          <ComicButton variant="primary" onClick={() => openCreateModal()} className="shrink-0">
            <Plus className="w-4 h-4" />
            <span>直接填写 RSS</span>
          </ComicButton>
        </div>

        {/* Team QQ group channel status indicator */}
        <div className="flex flex-wrap items-center gap-2 text-xs">
          {defaultChannel ? (
            <StampBadge tone="matcha">
              <CheckCircle2 className="w-3.5 h-3.5" />
              <span>已接入群推送：{defaultChannel.name}</span>
            </StampBadge>
          ) : (
            <StampBadge tone="warm">
              <MessageSquare className="w-3.5 h-3.5" />
              <span>管理员暂未开启群聊推送，你仍可先登记博客</span>
            </StampBadge>
          )}
          {!defaultChannel && user?.role === 'admin' && (
            <Link to="/webhooks" className="text-adzuki-dark font-semibold hover:underline">
              去配置群推送通道 →
            </Link>
          )}
          <span className="text-latte">
            不想把生活日常发到群里？添加时可直接选择过滤，或在「过滤规则」页自定义。
          </span>
        </div>

        <form onSubmit={handleDiscoverSubmit} className="flex flex-col sm:flex-row gap-2.5">
          <div className="relative flex-1">
            <Search className="w-4 h-4 text-latte absolute left-3.5 top-1/2 -translate-y-1/2" />
            <input
              type="url"
              value={discoverUrl}
              onChange={(e) => setDiscoverUrl(e.target.value)}
              placeholder="粘贴你的博客主页或 RSS 地址，例如 https://yourname.github.io"
              className="comic-input w-full pl-10 text-sm"
            />
          </div>
          <ComicButton
            type="submit"
            variant="butter"
            disabled={discoverMutation.isPending || !discoverUrl.trim()}
          >
            <Wand2 className="w-4 h-4" />
            <span>{discoverMutation.isPending ? '识别中…' : '自动识别博客'}</span>
          </ComicButton>
        </form>

        {discovered.length > 0 && (
          <div className="pt-4 border-t-2 border-dashed border-warm space-y-2">
            <div className="text-xs font-semibold text-latte">
              识别到以下订阅地址，点击即可登记：
            </div>
            <div className="grid grid-cols-1 md:grid-cols-2 gap-2.5">
              {discovered.map((d) => (
                <button
                  key={d.url}
                  type="button"
                  onClick={() => {
                    openCreateModal({
                      name: d.title || extractDomain(d.url),
                      feed_url: d.url,
                      site_url: discoverUrl.trim(),
                    });
                    setDiscovered([]);
                  }}
                  className="text-left p-3 rounded-2xl border-2 border-cocoa bg-butter-soft/50 hover:bg-butter-soft transition-colors flex items-center justify-between gap-2 cursor-pointer"
                >
                  <div className="min-w-0">
                    <div className="font-semibold text-sm text-cocoa truncate">
                      {d.title || extractDomain(d.url)}
                    </div>
                    <div className="text-xs text-latte font-mono truncate">{d.url}</div>
                  </div>
                  <StampBadge tone="adzuki">点此添加</StampBadge>
                </button>
              ))}
            </div>
          </div>
        )}
      </section>

      {/* Blog Cards Grid */}
      {feedsQuery.isLoading ? (
        <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-3 gap-5">
          {[1, 2, 3].map((i) => (
            <div key={i} className="comic-card h-56 animate-pulse bg-warm/60" />
          ))}
        </div>
      ) : feeds.length === 0 ? (
        <div className="comic-card bg-paper p-10 text-center flex flex-col items-center">
          <AzukiCharacter mood="empty" customUrl={pack.empty} className="w-44 h-36 mb-2" />
          <h2 className="font-display font-bold text-xl text-cocoa">
            还没登记你的博客呢！
          </h2>
          <p className="text-sm text-latte mt-1.5 max-w-md leading-relaxed">
            在上面粘贴你的博客地址让小豆泥自动识别，或者直接填好 RSS 链接。以后发布新的题解、学习笔记时，群里的小伙伴就能第一时间看到啦。
          </p>
          <div className="flex flex-wrap justify-center gap-3 mt-5">
            <ComicButton variant="primary" onClick={() => openCreateModal()}>
              <Plus className="w-4 h-4" />
              <span>登记我的第一个博客</span>
            </ComicButton>
          </div>
        </div>
      ) : (
        <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-3 gap-5 pt-2">
          {feeds.map((feed, idx) => {
            const ch = feed.webhook_id ? channelMap.get(feed.webhook_id) : undefined;
            const hasFilter = feed.filter_expr.trim().length > 0;
            const filterPresetId = matchFilterPreset(feed.filter_expr);
            const filterLabel =
              filterPresetId === 'skip_push'
                ? '已启用 skip-push 标记跳过'
                : filterPresetId === 'no_life'
                  ? '已过滤生活日常'
                  : filterPresetId === 'ctf_only'
                    ? '仅推 CTF / Writeup'
                    : filterPresetId === 'exclude_diary'
                      ? '已排除随笔总结'
                      : hasFilter
                        ? '已设自定义过滤'
                        : '全部文章推送';
            const isFailing = feed.consecutive_failures > 0;
            const tapeColor = TAPE_COLORS[idx % TAPE_COLORS.length];

            return (
              <motion.article
                key={feed.id}
                layout
                initial={{ opacity: 0, y: 12 }}
                animate={{ opacity: 1, y: 0 }}
                style={{ ['--tape-color' as string]: tapeColor }}
                className={`comic-card comic-card-hover washi-tape p-5 flex flex-col justify-between gap-4 ${
                  feed.is_enabled ? 'bg-paper' : 'bg-warm/65 opacity-80'
                }`}
              >
                <div className="space-y-3">
                  {/* Top row: Title & status stamp */}
                  <div className="flex items-start justify-between gap-2">
                    <div className="min-w-0">
                      <h2 className="font-display font-bold text-lg text-cocoa truncate" title={feed.name}>
                        {feed.name}
                      </h2>
                      <a
                        href={feed.site_url || feed.feed_url}
                        target="_blank"
                        rel="noreferrer"
                        className="inline-flex items-center gap-1 text-xs text-latte hover:text-adzuki-dark font-mono truncate max-w-full"
                      >
                        <span className="truncate">{extractDomain(feed.feed_url)}</span>
                        <ExternalLink className="w-3 h-3 shrink-0" />
                      </a>
                    </div>
                    {!feed.is_enabled ? (
                      <StampBadge tone="warm">已暂停</StampBadge>
                    ) : isFailing ? (
                      <StampBadge tone="rain">抓取异常</StampBadge>
                    ) : (
                      <StampBadge tone="matcha">同步中</StampBadge>
                    )}
                  </div>

                  {/* Readable status badges */}
                  <div className="flex flex-wrap gap-1.5">
                    {ch ? (
                      <StampBadge tone="adzuki">
                        <MessageSquare className="w-3 h-3" />
                        <span className="max-w-[130px] truncate">{ch.name}</span>
                      </StampBadge>
                    ) : feed.webhook_id ? (
                      <StampBadge tone="adzuki">
                        <MessageSquare className="w-3 h-3" />
                        <span>已开启群推送</span>
                      </StampBadge>
                    ) : (
                      <StampBadge tone="warm">暂不推送到群</StampBadge>
                    )}

                    <StampBadge tone={hasFilter ? 'butter' : 'warm'}>
                      <Filter className="w-3 h-3" />
                      <span>{filterLabel}</span>
                    </StampBadge>

                    <StampBadge tone="warm">
                      <Clock className="w-3 h-3" />
                      <span>{formatInterval(feed.interval_seconds)}</span>
                    </StampBadge>
                  </div>

                  {/* Error notice */}
                  {isFailing && (
                    <div className="rounded-xl bg-rain-soft border border-rain px-3 py-2 text-xs text-[#3B5978] flex items-start gap-1.5">
                      <AlertCircle className="w-4 h-4 shrink-0 mt-0.5" />
                      <span className="line-clamp-2">
                        最近 {feed.consecutive_failures} 次未能拉到更新，请确认博客链接可正常打开。
                      </span>
                    </div>
                  )}

                  <div className="text-[11px] text-latte flex justify-between">
                    <span>上次检查：{formatRelativeEpoch(feed.last_fetch_at)}</span>
                    <span>下次：{formatRelativeEpoch(feed.next_fetch_at)}</span>
                  </div>
                </div>

                {/* Action strip */}
                <div className="pt-3 border-t-2 border-dashed border-warm flex items-center justify-between gap-1 flex-wrap">
                  <div className="flex items-center gap-1">
                    <ComicButton
                      size="sm"
                      variant="butter"
                      className="px-2"
                      onClick={() => fetchMutation.mutate(feed.id)}
                      disabled={fetchingId === feed.id}
                      title="立刻检查有没有新文章"
                    >
                      <RefreshCw
                        className={`w-3.5 h-3.5 ${fetchingId === feed.id ? 'animate-spin' : ''}`}
                      />
                      <span>检查</span>
                    </ComicButton>
                    <Link to={`/dsl?feedId=${feed.id}`}>
                      <ComicButton size="sm" variant="secondary" className="px-2" title="设置过滤规则并测试">
                        <Filter className="w-3.5 h-3.5 text-adzuki" />
                        <span>过滤</span>
                      </ComicButton>
                    </Link>
                    <ComicButton
                      size="sm"
                      variant="secondary"
                      className="px-2"
                      onClick={() => setArticlesFeed(feed)}
                      title="查看已同步的文章"
                    >
                      <BookOpen className="w-3.5 h-3.5" />
                      <span>文章</span>
                    </ComicButton>
                  </div>
                  <div className="flex items-center gap-0.5">
                    <ComicButton
                      size="sm"
                      variant="ghost"
                      className="px-1.5"
                      onClick={() => openEditModal(feed)}
                    >
                      编辑
                    </ComicButton>
                    <ComicButton
                      size="sm"
                      variant="ghost"
                      className="px-1.5 text-adzuki-dark hover:bg-adzuki-soft"
                      onClick={() => {
                        if (window.confirm(`确定要移除博客「${feed.name}」吗？`)) {
                          deleteMutation.mutate(feed.id);
                        }
                      }}
                      aria-label={`移除 ${feed.name}`}
                    >
                      <Trash2 className="w-3.5 h-3.5" />
                    </ComicButton>
                  </div>
                </div>
              </motion.article>
            );
          })}
        </div>
      )}
        </>
      )}

      {/* Create / Edit Blog Modal */}
      <ComicModal
        open={editorOpen}
        onOpenChange={setEditorOpen}
        title={editingFeed ? `编辑博客「${editingFeed.name}」` : '登记我的博客'}
        subtitle="填好博客地址即可自动推送新文章到战队群；不想推生活日常可以直接在下方选择过滤"
      >
        <form onSubmit={handleSaveSubmit} className="space-y-4">
          {formError && (
            <div className="p-3 rounded-xl bg-adzuki-soft border-2 border-adzuki text-sm text-[#8F2F36]">
              {formError}
            </div>
          )}

          <div className="grid grid-cols-1 sm:grid-cols-2 gap-3.5">
            <div>
              <label className="block text-xs font-bold mb-1">博客名称 *</label>
              <input
                required
                className="comic-input w-full text-sm"
                value={form.name}
                onChange={(e) => setForm({ ...form, name: e.target.value })}
                placeholder="例如：Alice 的 CTF 笔记"
              />
            </div>
            <div>
              <label className="block text-xs font-bold mb-1">推送到群聊</label>
              <select
                className="comic-input w-full text-sm"
                value={form.webhook_id ?? ''}
                onChange={(e) => {
                  setChannelTouched(true);
                  setForm({
                    ...form,
                    webhook_id: e.target.value ? Number(e.target.value) : null,
                  });
                }}
              >
                {channels.map((ch) => (
                  <option key={ch.id} value={ch.id}>
                    {ch.name}
                    {ch.is_default ? '（默认）' : ''}
                  </option>
                ))}
                <option value="">暂不推群（仅同步记录）</option>
              </select>
            </div>
          </div>

          <div>
            <label className="block text-xs font-bold mb-1">RSS / Atom 地址 *</label>
            <input
              required
              type="url"
              className="comic-input w-full text-sm font-mono"
              value={form.feed_url}
              onChange={(e) => setForm({ ...form, feed_url: e.target.value })}
              placeholder="https://yourname.github.io/atom.xml"
            />
          </div>

          <div>
            <label className="block text-xs font-bold mb-1">博客主页（选填）</label>
            <input
              type="url"
              className="comic-input w-full text-sm font-mono"
              value={form.site_url ?? ''}
              onChange={(e) => setForm({ ...form, site_url: e.target.value })}
              placeholder="https://yourname.github.io"
            />
          </div>

          {/* Inline Life/CTF Filter Quick Selector */}
          <div className="rounded-2xl bg-butter-soft/45 border-2 border-cocoa/80 p-4 space-y-3">
            <div>
              <div className="text-xs font-bold text-cocoa flex items-center gap-1.5">
                <Filter className="w-3.5 h-3.5 text-adzuki-dark" />
                <span>哪些文章要推送到群里？（避免生活日常刷屏）</span>
              </div>
              <p className="text-[11px] text-latte mt-0.5">
                选一个常用方式就行，保存后也可以去「过滤规则」页细调并预览效果
              </p>
            </div>

            <div className="flex flex-wrap gap-2">
              {CTF_FILTER_PRESETS.slice(0, 4).map((preset) => (
                <button
                  key={preset.id}
                  type="button"
                  onClick={() => selectFilterPreset(preset.id)}
                  className={`px-3 py-1.5 rounded-full text-xs border-2 cursor-pointer transition-colors ${
                    filterMode === preset.id
                      ? 'bg-adzuki-soft border-cocoa text-cocoa font-bold shadow-[1px_1px_0px_#4A352A]'
                      : 'bg-paper border-latte-light text-latte hover:text-cocoa'
                  }`}
                >
                  {preset.label}
                </button>
              ))}
              <button
                type="button"
                onClick={() => setFilterMode('custom')}
                className={`px-3 py-1.5 rounded-full text-xs border-2 cursor-pointer transition-colors ${
                  filterMode === 'custom'
                    ? 'bg-adzuki-soft border-cocoa text-cocoa font-bold shadow-[1px_1px_0px_#4A352A]'
                    : 'bg-paper border-latte-light text-latte hover:text-cocoa'
                }`}
              >
                自定义条件
              </button>
            </div>

            {filterMode !== 'custom' && filterMode !== 'all' && (
              <div className="text-[11px] text-cocoa/80 bg-paper/90 rounded-xl px-3 py-2 border border-latte-light/70">
                {CTF_FILTER_PRESETS.find((p) => p.id === filterMode)?.shortDesc}
              </div>
            )}

            {filterMode === 'custom' && (
              <div className="space-y-1.5">
                <input
                  className="comic-input w-full text-xs font-mono"
                  value={form.filter_expr}
                  onChange={(e) => setForm({ ...form, filter_expr: e.target.value })}
                  placeholder='例如：not has_tag("生活") and not icontains(title, "日常")'
                />
                <div className="text-[11px] text-latte">
                  提示：需要语法提示或测试过滤效果，保存后点卡片上的「过滤」即可在线试跑。
                </div>
              </div>
            )}
          </div>

          {/* Collapsible Advanced Settings */}
          <details className="rounded-2xl bg-warm/70 border border-latte-light/80 p-3.5">
            <summary className="text-xs font-bold text-cocoa cursor-pointer flex items-center gap-1.5 select-none">
              <Settings2 className="w-3.5 h-3.5 text-latte" />
              <span>更多选项（检查频率与推送习惯）</span>
            </summary>

            <div className="mt-3.5 space-y-3.5">
              <div>
                <label className="block text-xs font-bold mb-1.5">更新检查频率</label>
                <div className="flex flex-wrap items-center gap-2">
                  {INTERVAL_PRESETS.filter((p) => p.value >= minInterval && p.value <= maxInterval).map(
                    (preset) => (
                      <button
                        key={preset.value}
                        type="button"
                        onClick={() => setForm({ ...form, interval_seconds: preset.value })}
                        className={`px-3 py-1 rounded-full text-xs border-[1.5px] cursor-pointer ${
                          form.interval_seconds === preset.value
                            ? 'bg-adzuki-soft border-adzuki text-cocoa font-bold'
                            : 'bg-paper border-latte-light text-latte hover:text-cocoa'
                        }`}
                      >
                        每 {preset.label}
                      </button>
                    ),
                  )}
                </div>
              </div>

              <PawSwitch
                checked={form.is_enabled}
                onCheckedChange={(v) => setForm({ ...form, is_enabled: v })}
                label="开启自动同步"
                description="关闭后会暂时停止检查这个博客的新文章"
              />
              <PawSwitch
                checked={form.skip_initial_items}
                onCheckedChange={(v) => setForm({ ...form, skip_initial_items: v })}
                label="只推送之后发布的新文章"
                description="推荐开启：刚添加时不会把历史旧文章一口气刷到群里"
              />
              <PawSwitch
                checked={form.notify_on_update}
                onCheckedChange={(v) => setForm({ ...form, notify_on_update: v })}
                label="文章修改后再次推送"
                description="同一篇文章后续改动内容时再往群里提醒一次"
              />

              <div className="pt-3 border-t border-dashed border-latte-light/80 space-y-2">
                <div className="text-xs font-bold text-cocoa">自定义 XML 命名空间映射（选填）</div>
                <NamespaceMapEditor rows={nsRows} onChange={setNsRows} />
              </div>
            </div>
          </details>

          <div className="flex justify-end gap-2.5 pt-2">
            <ComicButton type="button" variant="secondary" onClick={() => setEditorOpen(false)}>
              取消
            </ComicButton>
            <ComicButton type="submit" variant="primary" disabled={saveMutation.isPending}>
              <PawPrintIcon className="w-4 h-4" />
              <span>{saveMutation.isPending ? '保存中…' : '保存博客'}</span>
            </ComicButton>
          </div>
        </form>
      </ComicModal>

      {/* Synced Articles Modal */}
      <ComicModal
        open={Boolean(articlesFeed)}
        onOpenChange={(open) => !open && setArticlesFeed(null)}
        title={`已同步文章 · ${articlesFeed?.name ?? ''}`}
        subtitle="展示最近记录到的博客文章，以及是否通过你的过滤条件"
        maxWidthClass="max-w-3xl"
      >
        {articlesQuery.isLoading ? (
          <div className="py-10 text-center text-sm text-latte">正在翻看文章记录…</div>
        ) : (articlesQuery.data?.articles ?? []).length === 0 ? (
          <div className="py-10 text-center text-sm text-latte">
            还没有同步到文章记录，点卡片上的「检查」试试吧。
          </div>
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
                    <StampBadge tone="matcha">已推送</StampBadge>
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
                  <p className="text-xs text-[#3B5978] bg-rain-soft rounded-xl p-2.5 border border-rain">
                    过滤规则运行遇到问题，可前往「过滤规则」页检查。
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
    </div>
  );
};
