import React, { useState } from 'react';
import { Link } from 'react-router-dom';
import { useMutation, useQuery, useQueryClient } from '@tanstack/react-query';
import {
  Activity,
  Cpu,
  Crown,
  FileClock,
  RefreshCw,
  Search,
  Send,
  ShieldAlert,
  Users,
} from 'lucide-react';
import { api, ApiError } from '@/api/client';
import type { UserRole } from '@/api/types';
import { useAuth } from '@/auth/AuthContext';
import { ComicButton, StampBadge } from '@/components/ui';
import { formatEpoch } from '@/lib/format';
import { useMascot } from '@/mascot/MascotContext';

export const AdminPage: React.FC = () => {
  const { user: currentUser } = useAuth();
  const { say } = useMascot();
  const queryClient = useQueryClient();
  const [searchQ, setSearchQ] = useState('');

  const statsQuery = useQuery({
    queryKey: ['admin-stats'],
    queryFn: () => api.adminStats(),
  });
  const usersQuery = useQuery({
    queryKey: ['admin-users', searchQ],
    queryFn: () => api.adminListUsers(searchQ),
  });
  const llmQuery = useQuery({
    queryKey: ['admin-llm'],
    queryFn: () => api.adminLlm(),
  });
  const auditQuery = useQuery({
    queryKey: ['admin-audit'],
    queryFn: () => api.adminAuditLogs(50, 0),
  });

  const updateUserMutation = useMutation({
    mutationFn: (args: { id: number; role?: UserRole; is_active?: boolean }) =>
      api.adminUpdateUser(args.id, { role: args.role, is_active: args.is_active }),
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['admin-users'] });
      queryClient.invalidateQueries({ queryKey: ['admin-stats'] });
      queryClient.invalidateQueries({ queryKey: ['admin-audit'] });
      say('happy', '队员权限已更新！', 4000);
    },
    onError: (err) => {
      say('angry', err instanceof ApiError ? err.message : '操作失败', 5000);
    },
  });

  const reloadLlmMutation = useMutation({
    mutationFn: () => api.adminReloadLlm(),
    onSuccess: (res) => {
      queryClient.invalidateQueries({ queryKey: ['admin-llm'] });
      queryClient.invalidateQueries({ queryKey: ['dsl-reference'] });
      queryClient.invalidateQueries({ queryKey: ['admin-audit'] });
      say('happy', `摘要服务配置已重新加载，当前可用 ${res.llm.presets.length} 个预设。`, 5000);
    },
    onError: (err) => {
      say('wet', err instanceof ApiError ? err.message : '重载失败', 6000);
    },
  });

  const stats = statsQuery.data;
  const users = usersQuery.data?.users ?? [];
  const llm = llmQuery.data;
  const logs = auditQuery.data?.audit_logs ?? [];

  return (
    <div className="space-y-6">
      {/* Header */}
      <section className="comic-card bg-butter-soft/60 p-5 flex flex-col sm:flex-row sm:items-center justify-between gap-3">
        <div>
          <h1 className="font-display font-bold text-2xl text-cocoa flex items-center gap-2">
            <Crown className="w-6 h-6 text-[#B87C10]" />
            <span>战队管理</span>
          </h1>
          <p className="text-xs sm:text-sm text-latte mt-0.5">
            查看队员博客接入概况、管理成员权限、群推送通道与服务配置
          </p>
        </div>
        <div className="flex flex-wrap items-center gap-2">
          <Link to="/webhooks">
            <ComicButton variant="primary" size="sm">
              <Send className="w-3.5 h-3.5" />
              <span>群推送设置</span>
            </ComicButton>
          </Link>
          <ComicButton
            variant="secondary"
            size="sm"
            onClick={() => {
              statsQuery.refetch();
              usersQuery.refetch();
              llmQuery.refetch();
              auditQuery.refetch();
            }}
          >
            <RefreshCw className="w-3.5 h-3.5" />
            <span>刷新数据</span>
          </ComicButton>
        </div>
      </section>

      {/* 4 Overview Cards */}
      {stats && (
        <section className="grid grid-cols-2 lg:grid-cols-4 gap-4">
          <div className="comic-card bg-paper p-4">
            <div className="text-xs font-bold text-latte flex items-center gap-1.5">
              <Users className="w-4 h-4 text-adzuki" />
              <span>队员人数</span>
            </div>
            <div className="font-display font-bold text-3xl text-cocoa mt-1">
              {stats.active_users}
              <span className="text-sm font-normal text-latte"> / {stats.total_users}</span>
            </div>
            <div className="text-[11px] text-latte mt-1">活跃 / 总计</div>
          </div>

          <div className="comic-card bg-paper p-4">
            <div className="text-xs font-bold text-latte flex items-center gap-1.5">
              <Activity className="w-4 h-4 text-[#2C6B44]" />
              <span>已接入博客</span>
            </div>
            <div className="font-display font-bold text-3xl text-cocoa mt-1">
              {stats.enabled_feeds}
              <span className="text-sm font-normal text-latte"> / {stats.total_feeds}</span>
            </div>
            <div className="text-[11px] text-latte mt-1">
              抓取异常：{stats.failing_feeds} · 推送通道：{stats.total_webhooks}
            </div>
          </div>

          <div className="comic-card bg-paper p-4">
            <div className="text-xs font-bold text-latte flex items-center gap-1.5">
              <ShieldAlert className="w-4 h-4 text-rain" />
              <span>24h 群推送</span>
            </div>
            <div className="font-display font-bold text-3xl text-[#2C6B44] mt-1">
              {stats.succeeded_deliveries_24h}
            </div>
            <div className="text-[11px] text-latte mt-1">
              失败：{stats.failed_deliveries_24h} · 队列中：{stats.pending_deliveries}
            </div>
          </div>

          <div className="comic-card bg-paper p-4">
            <div className="text-xs font-bold text-latte flex items-center gap-1.5">
              <Cpu className="w-4 h-4 text-[#B87C10]" />
              <span>24h 摘要生成</span>
            </div>
            <div className="font-display font-bold text-3xl text-cocoa mt-1">
              {stats.llm_calls_24h}
            </div>
            <div className="text-[11px] text-latte mt-1">异常：{stats.llm_errors_24h}</div>
          </div>
        </section>
      )}

      {/* Member Roster */}
      <section className="comic-card bg-paper p-5 space-y-4">
        <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-3">
          <h2 className="font-display font-bold text-lg flex items-center gap-2">
            <Users className="w-5 h-5 text-adzuki" />
            <span>队员名册（共 {users.length} 位）</span>
          </h2>
          <div className="relative w-full sm:w-72">
            <Search className="w-4 h-4 text-latte absolute left-3 top-1/2 -translate-y-1/2" />
            <input
              value={searchQ}
              onChange={(e) => setSearchQ(e.target.value)}
              placeholder="按昵称或邮箱搜索队员…"
              className="comic-input w-full pl-9 text-xs"
            />
          </div>
        </div>

        <div className="overflow-x-auto">
          <table className="w-full text-left border-collapse text-xs">
            <thead>
              <tr className="border-b-2 border-cocoa text-latte">
                <th className="py-2 pr-3">队员</th>
                <th className="py-2 px-3">身份与状态</th>
                <th className="py-2 px-3">博客 / 推送</th>
                <th className="py-2 px-3">最近登录</th>
                <th className="py-2 pl-3 text-right">管理操作</th>
              </tr>
            </thead>
            <tbody className="divide-y divide-warm">
              {users.map((u) => {
                const isSelf = u.id === currentUser?.id;
                return (
                  <tr key={u.id} className="hover:bg-cream/60">
                    <td className="py-3 pr-3">
                      <div className="font-bold text-cocoa">
                        {u.display_name || '(未命名)'}{' '}
                        {isSelf && <span className="text-adzuki">(你自己)</span>}
                      </div>
                      <div className="text-latte font-mono">{u.email || u.subject}</div>
                    </td>
                    <td className="py-3 px-3">
                      <div className="flex flex-wrap gap-1">
                        <StampBadge tone={u.role === 'admin' ? 'butter' : 'warm'}>
                          {u.role === 'admin' ? '管理员' : '队员'}
                        </StampBadge>
                        <StampBadge tone={u.is_active ? 'matcha' : 'rain'}>
                          {u.is_active ? '正常' : '已停用'}
                        </StampBadge>
                      </div>
                    </td>
                    <td className="py-3 px-3 font-mono">
                      博客 {u.feed_count} · 推送 {u.delivery_count}
                    </td>
                    <td className="py-3 px-3 text-latte">{formatEpoch(u.last_login_at)}</td>
                    <td className="py-3 pl-3 text-right">
                      <div className="inline-flex gap-1.5">
                        <ComicButton
                          size="sm"
                          variant="secondary"
                          disabled={isSelf || updateUserMutation.isPending}
                          onClick={() =>
                            updateUserMutation.mutate({
                              id: u.id,
                              role: u.role === 'admin' ? 'user' : 'admin',
                            })
                          }
                        >
                          {u.role === 'admin' ? '取消管理员' : '设为管理员'}
                        </ComicButton>
                        <ComicButton
                          size="sm"
                          variant={u.is_active ? 'danger' : 'butter'}
                          disabled={isSelf || updateUserMutation.isPending}
                          onClick={() =>
                            updateUserMutation.mutate({
                              id: u.id,
                              is_active: !u.is_active,
                            })
                          }
                        >
                          {u.is_active ? '停用' : '恢复'}
                        </ComicButton>
                      </div>
                    </td>
                  </tr>
                );
              })}
            </tbody>
          </table>
        </div>
      </section>

      {/* Summary Service Config Reload */}
      <section className="comic-card bg-paper p-5 space-y-4">
        <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-3">
          <div>
            <h2 className="font-display font-bold text-lg flex items-center gap-2">
              <Cpu className="w-5 h-5 text-[#B87C10]" />
              <span>摘要服务配置</span>
            </h2>
            {llm && (
              <p className="text-xs text-latte mt-0.5">
                默认预设：<code>{llm.default_abstract_preset}</code> · 当前共 {llm.presets.length} 个可用预设
              </p>
            )}
          </div>
          <ComicButton
            variant="butter"
            disabled={reloadLlmMutation.isPending}
            onClick={() => reloadLlmMutation.mutate()}
          >
            <RefreshCw className={`w-4 h-4 ${reloadLlmMutation.isPending ? 'animate-spin' : ''}`} />
            <span>重新加载配置</span>
          </ComicButton>
        </div>

        {llm && (
          <div className="grid grid-cols-1 lg:grid-cols-2 gap-4">
            <div className="space-y-2">
              <div className="text-xs font-bold text-latte">服务节点</div>
              {(llm.providers ?? []).map((p) => (
                <div
                  key={p.name}
                  className="rounded-2xl border border-latte-light bg-cream/70 p-3 text-xs space-y-1"
                >
                  <div className="flex items-center justify-between">
                    <span className="font-mono font-bold text-cocoa">{p.name}</span>
                    <div className="flex gap-1">
                      <StampBadge tone="warm">{p.protocol}</StampBadge>
                      <StampBadge tone={p.has_api_key ? 'matcha' : 'rain'}>
                        {p.has_api_key ? '密钥已配置' : '未配置密钥'}
                      </StampBadge>
                    </div>
                  </div>
                  <div className="font-mono text-latte truncate">{p.base_url}</div>
                </div>
              ))}
            </div>

            <div className="space-y-2">
              <div className="text-xs font-bold text-latte">可用预设</div>
              {llm.presets.map((p) => (
                <div
                  key={p.name}
                  className="rounded-2xl border border-latte-light bg-cream/70 p-3 text-xs space-y-1"
                >
                  <div className="flex items-center justify-between">
                    <span className="font-mono font-bold text-cocoa">{p.name}</span>
                    <div className="flex gap-1">
                      <StampBadge tone={p.is_default_abstract ? 'adzuki' : 'warm'}>
                        {p.is_default_abstract ? '默认' : p.mode}
                      </StampBadge>
                      {p.provider && <StampBadge tone="butter">{p.provider}</StampBadge>}
                    </div>
                  </div>
                  <div className="font-mono text-latte">model: {p.model ?? '-'}</div>
                  {p.description && <div className="text-cocoa/80">{p.description}</div>}
                </div>
              ))}
            </div>
          </div>
        )}
      </section>

      {/* Audit Log Timeline */}
      <section className="comic-card bg-paper p-5 space-y-3">
        <h2 className="font-display font-bold text-lg flex items-center gap-2">
          <FileClock className="w-5 h-5 text-latte" />
          <span>操作记录（最近 50 条）</span>
        </h2>
        {logs.length === 0 ? (
          <div className="text-xs text-latte py-4">暂无管理操作记录。</div>
        ) : (
          <div className="space-y-2">
            {logs.map((l) => (
              <div
                key={l.id}
                className="rounded-xl border border-latte-light/80 bg-cream/60 px-3.5 py-2.5 text-xs flex flex-col sm:flex-row sm:items-center justify-between gap-2"
              >
                <div className="space-y-0.5">
                  <div className="flex flex-wrap items-center gap-1.5">
                    <StampBadge tone="warm">{l.action}</StampBadge>
                    <span className="font-mono text-cocoa">
                      {l.target_type}:{l.target_id}
                    </span>
                    {l.actor_user_id && (
                      <span className="text-latte">操作人 #{l.actor_user_id}</span>
                    )}
                  </div>
                  <div className="font-mono text-[11px] text-latte break-all">
                    {typeof l.detail === 'string' ? l.detail : JSON.stringify(l.detail)}
                  </div>
                </div>
                <span className="text-[11px] text-latte shrink-0">
                  {formatEpoch(l.created_at)}
                </span>
              </div>
            ))}
          </div>
        )}
      </section>
    </div>
  );
};
