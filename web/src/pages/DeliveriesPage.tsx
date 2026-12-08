import React, { useMemo, useState } from 'react';
import { useMutation, useQuery, useQueryClient } from '@tanstack/react-query';
import {
  Bell,
  CheckCircle2,
  Clock,
  ExternalLink,
  MessageSquare,
  RefreshCw,
  RotateCcw,
  XCircle,
} from 'lucide-react';
import { api, ApiError } from '@/api/client';
import type { DeliveryStatus } from '@/api/types';
import { useAuth } from '@/auth/AuthContext';
import { ComicButton, StampBadge } from '@/components/ui';
import { formatEpoch, formatRelativeEpoch, prettyJson } from '@/lib/format';
import { AzukiCharacter } from '@/mascot/AzukiCharacter';
import { useMascot } from '@/mascot/MascotContext';

const STATUS_META: Record<
  DeliveryStatus,
  { label: string; tone: 'matcha' | 'butter' | 'rain' | 'warm' }
> = {
  succeeded: { label: '已推送到群', tone: 'matcha' },
  pending: { label: '等待推送', tone: 'warm' },
  retrying: { label: '重试中', tone: 'butter' },
  failed: { label: '推送失败', tone: 'rain' },
};

export const DeliveriesPage: React.FC = () => {
  const { user } = useAuth();
  const queryClient = useQueryClient();
  const { say, pack } = useMascot();

  const [statusFilter, setStatusFilter] = useState<string>('');
  const [feedFilter, setFeedFilter] = useState<string>('');
  const [retryingId, setRetryingId] = useState<number | null>(null);

  const isAdmin = user?.role === 'admin';

  const feedsQuery = useQuery({
    queryKey: ['feeds'],
    queryFn: () => api.listFeeds(),
  });
  const channelsQuery = useQuery({
    queryKey: ['channels'],
    queryFn: () => api.listChannels(),
  });
  const deliveriesQuery = useQuery({
    queryKey: ['deliveries', statusFilter, feedFilter],
    queryFn: () =>
      api.listDeliveries({
        status: statusFilter || undefined,
        feed_id: feedFilter ? Number(feedFilter) : undefined,
        limit: 80,
      }),
    refetchInterval: 15_000,
  });

  const feedNames = useMemo(() => {
    const m = new Map<number, string>();
    for (const f of feedsQuery.data?.feeds ?? []) m.set(f.id, f.name);
    return m;
  }, [feedsQuery.data]);

  const channelNames = useMemo(() => {
    const m = new Map<number, string>();
    for (const c of channelsQuery.data?.channels ?? []) m.set(c.id, c.name);
    return m;
  }, [channelsQuery.data]);

  const retryMutation = useMutation({
    mutationFn: (id: number) => api.retryDelivery(id),
    onMutate: (id) => {
      setRetryingId(id);
      say('sniff', '猫把这篇文章重新叼回队列啦，马上再推一次到群里！');
    },
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['deliveries'] });
      say('happy', '已经重新排队推送，稍等片刻群里就能看到啦~', 4000);
    },
    onError: (err) => {
      say('wet', err instanceof ApiError ? err.message : '重新推送失败', 5000);
    },
    onSettled: () => setRetryingId(null),
  });

  const deliveries = deliveriesQuery.data?.deliveries ?? [];

  return (
    <div className="space-y-5">
      {/* Header & Filter Bar */}
      <section className="comic-card bg-paper p-5 flex flex-col md:flex-row md:items-center justify-between gap-4">
        <div>
          <h1 className="font-display font-bold text-2xl text-cocoa flex items-center gap-2">
            <Bell className="w-6 h-6 text-rain" />
            <span>推送记录</span>
          </h1>
          <p className="text-xs sm:text-sm text-latte mt-0.5">
            查看你发的新文章是否已成功推送到战队群，遇到偶发失败可以一键重推。
          </p>
        </div>

        <div className="flex flex-wrap items-center gap-2">
          <select
            className="comic-input text-xs"
            value={statusFilter}
            onChange={(e) => setStatusFilter(e.target.value)}
            aria-label="按推送状态筛选"
          >
            <option value="">全部状态</option>
            <option value="succeeded">已推送到群</option>
            <option value="pending">等待推送</option>
            <option value="retrying">重试中</option>
            <option value="failed">推送失败</option>
          </select>

          <select
            className="comic-input text-xs"
            value={feedFilter}
            onChange={(e) => setFeedFilter(e.target.value)}
            aria-label="按博客筛选"
          >
            <option value="">全部博客</option>
            {(feedsQuery.data?.feeds ?? []).map((f) => (
              <option key={f.id} value={f.id}>
                {f.name}
              </option>
            ))}
          </select>

          <ComicButton
            size="sm"
            variant="secondary"
            onClick={() => deliveriesQuery.refetch()}
          >
            <RefreshCw className={`w-3.5 h-3.5 ${deliveriesQuery.isFetching ? 'animate-spin' : ''}`} />
            <span>刷新</span>
          </ComicButton>
        </div>
      </section>

      {/* Push History List */}
      {deliveriesQuery.isLoading ? (
        <div className="space-y-3">
          {[1, 2, 3].map((i) => (
            <div key={i} className="comic-card h-24 animate-pulse bg-warm/60" />
          ))}
        </div>
      ) : deliveries.length === 0 ? (
        <div className="comic-card bg-paper p-10 text-center flex flex-col items-center">
          <AzukiCharacter mood="idle" customUrl={pack.idle} className="w-40 h-32 mb-2" />
          <h2 className="font-display font-bold text-xl text-cocoa">还没有群推送记录</h2>
          <p className="text-sm text-latte mt-1 max-w-md">
            等你的博客发布了新文章，小豆泥就会自动推到战队群，并在这里留下一条记录。
          </p>
        </div>
      ) : (
        <div className="space-y-3.5">
          {deliveries.map((d) => {
            const meta = STATUS_META[d.status] ?? { label: d.status, tone: 'warm' as const };
            const channelLabel =
              d.channel_name ||
              (d.webhook_id ? channelNames.get(d.webhook_id) : undefined) ||
              '战队群聊';
            return (
              <article key={d.id} className="comic-card bg-paper p-4 sm:p-5 space-y-2.5">
                <div className="flex flex-col sm:flex-row sm:items-start justify-between gap-3">
                  <div className="space-y-1.5 min-w-0">
                    <div className="flex flex-wrap items-center gap-2">
                      <StampBadge tone={meta.tone}>
                        {d.status === 'succeeded' ? (
                          <CheckCircle2 className="w-3.5 h-3.5" />
                        ) : d.status === 'failed' ? (
                          <XCircle className="w-3.5 h-3.5" />
                        ) : (
                          <Clock className="w-3.5 h-3.5" />
                        )}
                        <span>{meta.label}</span>
                      </StampBadge>

                      <span className="font-bold text-sm text-cocoa">
                        {feedNames.get(d.feed_id) || `博客 #${d.feed_id}`}
                      </span>

                      <StampBadge tone="adzuki">
                        <MessageSquare className="w-3 h-3" />
                        <span>{channelLabel}</span>
                      </StampBadge>
                    </div>

                    {d.article_title ? (
                      d.article_url ? (
                        <a
                          href={d.article_url}
                          target="_blank"
                          rel="noreferrer"
                          className="text-sm font-semibold text-cocoa hover:text-adzuki-dark inline-flex items-center gap-1 max-w-full"
                        >
                          <span className="truncate">{d.article_title}</span>
                          <ExternalLink className="w-3.5 h-3.5 shrink-0" />
                        </a>
                      ) : (
                        <div className="text-sm font-semibold text-cocoa truncate">
                          {d.article_title}
                        </div>
                      )
                    ) : (
                      <div className="text-xs text-latte">推送记录 #{d.id}</div>
                    )}
                  </div>

                  <div className="flex items-center gap-2.5 shrink-0">
                    <div className="text-right text-xs text-latte">
                      <div>{formatRelativeEpoch(d.completed_at ?? d.created_at)}</div>
                      <div className="text-[11px]">{formatEpoch(d.created_at)}</div>
                    </div>

                    {(d.status === 'failed' || d.status === 'retrying') && (
                      <ComicButton
                        size="sm"
                        variant="primary"
                        disabled={retryingId === d.id}
                        onClick={() => retryMutation.mutate(d.id)}
                      >
                        <RotateCcw className="w-3.5 h-3.5" />
                        <span>重新推送</span>
                      </ComicButton>
                    )}
                  </div>
                </div>

                {d.last_error && (
                  <div className="rounded-xl bg-rain-soft border border-rain px-3 py-2 text-xs text-[#3B5978] break-all">
                    {d.last_error}
                  </div>
                )}

                {isAdmin && (d.target_url || d.request_body) && (
                  <details className="text-xs text-latte pt-1">
                    <summary className="cursor-pointer hover:text-cocoa font-semibold">
                      排查详情（仅管理员可见）
                    </summary>
                    <div className="mt-2 space-y-1.5">
                      {d.target_url && (
                        <div className="font-mono text-[11px] text-cocoa break-all">
                          {d.http_method} {d.target_url}
                          {d.last_http_status ? ` · HTTP ${d.last_http_status}` : ''} · 尝试{' '}
                          {d.attempt_count}/{d.max_attempts}
                        </div>
                      )}
                      {d.request_body && (
                        <pre className="p-3 rounded-xl bg-cream border border-latte-light font-mono text-[11px] text-cocoa overflow-x-auto whitespace-pre-wrap">
                          {prettyJson(d.request_body)}
                        </pre>
                      )}
                    </div>
                  </details>
                )}
              </article>
            );
          })}
        </div>
      )}
    </div>
  );
};
