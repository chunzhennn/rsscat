import React, { useRef, useState } from 'react';
import { useMutation, useQuery, useQueryClient } from '@tanstack/react-query';
import {
  BellRing,
  CheckCircle2,
  KeyRound,
  Plus,
  Send,
  ShieldCheck,
  Star,
  Trash2,
  Users,
  X,
  XCircle,
} from 'lucide-react';
import { api, ApiError } from '@/api/client';
import type { Webhook, WebhookPayloadInput, WebhookPreset, WebhookTestResult } from '@/api/types';
import {
  ComicButton,
  ComicModal,
  PawPrintIcon,
  PawSwitch,
  StampBadge,
} from '@/components/ui';
import { formatEpoch, prettyJson } from '@/lib/format';
import { AzukiCharacter } from '@/mascot/AzukiCharacter';
import { useMascot } from '@/mascot/MascotContext';

const TEMPLATE_VARS = [
  '{{title}}',
  '{{description}}',
  '{{link}}',
  '{{feed_name}}',
  '{{feed_url}}',
  '{{author}}',
  '{{$tags}}',
  '{{$published_at}}',
];

const LIBQQBOT_FALLBACK_PRESET: WebhookPreset = {
  id: 'libqqbot',
  name: 'libqqbot (botd rsscat 插件)',
  http_method: 'POST',
  headers: {},
  body_template:
    '{"event":"article.matched","title":"{{title}}","description":"{{description}}","link":"{{link}}","author":"{{author}}","tags":{{$tags}},"published_at":{{$published_at}},"delivered_at":{{$delivered_at}},"feed":{"name":"{{feed_name}}","url":"{{feed_url}}"}}',
  description:
    '对接 libqqbot botd rsscat_receiver.so 插件（POST /rsscat/webhook），需填写相同的 signing_secret 完成 HMAC-SHA256 签名认证。',
};

interface HeaderRow {
  key: string;
  value: string;
}

export const WebhooksPage: React.FC = () => {
  const queryClient = useQueryClient();
  const { say, pack } = useMascot();

  const [modalOpen, setModalOpen] = useState(false);
  const [editing, setEditing] = useState<Webhook | null>(null);
  const [testingId, setTestingId] = useState<number | null>(null);
  const [lastTest, setLastTest] = useState<{ id: number; result: WebhookTestResult } | null>(null);

  const [name, setName] = useState('');
  const [url, setUrl] = useState('');
  const [httpMethod, setHttpMethod] = useState('POST');
  const [headerRows, setHeaderRows] = useState<HeaderRow[]>([]);
  const [bodyTemplate, setBodyTemplate] = useState('');
  const [timeoutMs, setTimeoutMs] = useState(10000);
  const [isEnabled, setIsEnabled] = useState(true);
  const [isShared, setIsShared] = useState(true);
  const [isDefault, setIsDefault] = useState(false);
  const [secretAction, setSecretAction] = useState<'keep' | 'set' | 'clear'>('keep');
  const [signingSecret, setSigningSecret] = useState('');
  const [formError, setFormError] = useState('');

  const bodyAreaRef = useRef<HTMLTextAreaElement | null>(null);

  const webhooksQuery = useQuery({
    queryKey: ['webhooks'],
    queryFn: () => api.listWebhooks(),
  });
  const presetsQuery = useQuery({
    queryKey: ['webhook-presets'],
    queryFn: () => api.getWebhookPresets(),
    staleTime: 300_000,
  });

  const webhooks = webhooksQuery.data?.webhooks ?? [];
  const hasExistingDefault = webhooks.some((w) => w.is_shared && w.is_default);
  const backendPresets = presetsQuery.data?.presets ?? [];
  const presets = backendPresets.some((p) => p.id === 'libqqbot')
    ? backendPresets
    : [LIBQQBOT_FALLBACK_PRESET, ...backendPresets];
  const libqqbotPreset = presets.find((p) => p.id === 'libqqbot') ?? LIBQQBOT_FALLBACK_PRESET;

  const saveMutation = useMutation({
    mutationFn: async () => {
      const headers: Record<string, string> = {};
      for (const r of headerRows) {
        if (r.key.trim()) headers[r.key.trim()] = r.value;
      }
      const payload: WebhookPayloadInput = {
        name: name.trim(),
        url: url.trim(),
        http_method: httpMethod,
        headers,
        body_template: bodyTemplate,
        timeout_ms: timeoutMs,
        is_enabled: isEnabled,
        is_shared: isShared || isDefault,
        is_default: isDefault,
      };
      if (!editing) {
        if (signingSecret.trim()) payload.signing_secret = signingSecret.trim();
        return api.createWebhook(payload);
      }
      if (secretAction === 'set') {
        payload.signing_secret = signingSecret.trim();
      } else if (secretAction === 'clear') {
        payload.signing_secret = null;
      }
      return api.updateWebhook(editing.id, payload);
    },
    onSuccess: (res) => {
      queryClient.invalidateQueries({ queryKey: ['webhooks'] });
      queryClient.invalidateQueries({ queryKey: ['channels'] });
      setModalOpen(false);
      setFormError('');
      say('happy', `群推送通道「${res.webhook.name}」配置完成！队员可以直接使用了~`, 5000);
    },
    onError: (err) => {
      const msg = err instanceof ApiError ? err.message : '保存失败';
      setFormError(msg);
      say('angry', `通道配置未通过：${msg}`, 6000);
    },
  });

  const deleteMutation = useMutation({
    mutationFn: (id: number) => api.deleteWebhook(id),
    onSuccess: () => {
      queryClient.invalidateQueries({ queryKey: ['webhooks'] });
      queryClient.invalidateQueries({ queryKey: ['channels'] });
      say('idle', '已删除该群推送通道。', 4000);
    },
    onError: (err) => {
      say('angry', err instanceof ApiError ? err.message : '删除失败', 5000);
    },
  });

  const testMutation = useMutation({
    mutationFn: (id: number) => api.testWebhook(id),
    onMutate: (id) => {
      setTestingId(id);
      say('sniff', '正在往 QQ 机器人后端发送一条测试消息…');
    },
    onSuccess: (res, id) => {
      setLastTest({ id, result: res });
      if (res.ok) {
        say('happy', `测试消息送达成功（HTTP ${res.http_status}，${res.latency_ms}ms），快去群里看看！`, 6000);
      } else {
        say('wet', `测试推送失败：${res.error || `HTTP ${res.http_status}`}`, 6000);
      }
    },
    onError: (err) => {
      say('wet', err instanceof ApiError ? err.message : '测试发送出错', 6000);
    },
    onSettled: () => setTestingId(null),
  });

  const openFromPreset = (preset?: WebhookPreset) => {
    setEditing(null);
    setFormError('');
    setName(preset?.id === 'libqqbot' ? '战队 QQ 群 (botd)' : preset ? preset.name : '');
    setUrl(preset?.id === 'libqqbot' ? 'http://127.0.0.1:18082/rsscat/webhook' : '');
    setHttpMethod(preset?.http_method === 'PUT' ? 'PUT' : 'POST');
    setHeaderRows(
      preset ? Object.entries(preset.headers).map(([key, value]) => ({ key, value })) : [],
    );
    setBodyTemplate(prettyJson(preset?.body_template ?? libqqbotPreset.body_template));
    setTimeoutMs(10000);
    setIsEnabled(true);
    setIsShared(true);
    setIsDefault(!hasExistingDefault);
    setSecretAction('set');
    setSigningSecret('');
    setModalOpen(true);
  };

  const openEdit = (wh: Webhook) => {
    setEditing(wh);
    setFormError('');
    setName(wh.name);
    setUrl(wh.url);
    setHttpMethod(wh.http_method === 'PUT' ? 'PUT' : 'POST');
    setHeaderRows(Object.entries(wh.headers ?? {}).map(([key, value]) => ({ key, value })));
    setBodyTemplate(prettyJson(wh.body_template));
    setTimeoutMs(wh.timeout_ms);
    setIsEnabled(wh.is_enabled);
    setIsShared(wh.is_shared);
    setIsDefault(wh.is_default);
    setSecretAction('keep');
    setSigningSecret('');
    setModalOpen(true);
  };

  const insertVar = (token: string) => {
    const el = bodyAreaRef.current;
    if (!el) {
      setBodyTemplate((prev) => prev + token);
      return;
    }
    const start = el.selectionStart;
    const end = el.selectionEnd;
    const next = bodyTemplate.slice(0, start) + token + bodyTemplate.slice(end);
    setBodyTemplate(next);
    requestAnimationFrame(() => {
      el.focus();
      el.setSelectionRange(start + token.length, start + token.length);
    });
  };

  return (
    <div className="space-y-6">
      {/* Header & Preset Selector (Admin Only) */}
      <section className="comic-card bg-paper p-5 sm:p-6 space-y-4">
        <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-3">
          <div>
            <h1 className="font-display font-bold text-2xl text-cocoa flex items-center gap-2">
              <Send className="w-6 h-6 text-[#2C6B44]" />
              <span>群推送设置（管理员）</span>
            </h1>
            <p className="text-xs sm:text-sm text-latte mt-0.5">
              预先配置对接 QQ 机器人后端的群推送通道。设为「全队共享」和「默认群聊」后，队员登记博客时会自动绑定，且不会向队员暴露内部推送地址和密钥。
            </p>
          </div>
          <ComicButton variant="primary" onClick={() => openFromPreset(libqqbotPreset)}>
            <Plus className="w-4 h-4" />
            <span>新增群推送通道</span>
          </ComicButton>
        </div>

        <div>
          <div className="text-xs font-bold text-latte mb-2">
            快速模板（点击套用模板新建）：
          </div>
          <div className="grid grid-cols-2 sm:grid-cols-4 lg:grid-cols-8 gap-2">
            {presets.map((p) => (
              <button
                key={p.id}
                type="button"
                onClick={() => openFromPreset(p)}
                className={`p-2.5 rounded-2xl border-2 border-cocoa transition-all hover:-translate-y-0.5 text-left cursor-pointer shadow-[2px_2px_0px_#4A352A] ${
                  p.id === 'libqqbot'
                    ? 'bg-adzuki-soft/80 hover:bg-adzuki-soft'
                    : 'bg-warm/70 hover:bg-butter-soft'
                }`}
                title={p.description}
              >
                <div className="font-display font-bold text-xs text-cocoa truncate">
                  {p.id === 'libqqbot' ? 'libqqbot' : p.id}
                </div>
                <div className="text-[11px] text-latte truncate mt-0.5">{p.name}</div>
              </button>
            ))}
          </div>
        </div>
      </section>

      {/* Configured Channels List */}
      {webhooksQuery.isLoading ? (
        <div className="grid grid-cols-1 md:grid-cols-2 gap-5">
          {[1, 2].map((i) => (
            <div key={i} className="comic-card h-44 animate-pulse bg-warm/60" />
          ))}
        </div>
      ) : webhooks.length === 0 ? (
        <div className="comic-card bg-paper p-10 text-center flex flex-col items-center">
          <AzukiCharacter mood="idle" customUrl={pack.idle} className="w-40 h-32 mb-2" />
          <h2 className="font-display font-bold text-xl text-cocoa">还没有配置群推送通道</h2>
          <p className="text-sm text-latte mt-1 max-w-md">
            点上方「QQ 机器人」模板，填好 QQ Bot 后端的推送接口并开启「全队共享」和「默认群聊」，队员就能直接开始登记博客了。
          </p>
        </div>
      ) : (
        <div className="grid grid-cols-1 md:grid-cols-2 gap-5">
          {webhooks.map((wh) => {
            const testInfo = lastTest?.id === wh.id ? lastTest.result : null;
            return (
              <div
                key={wh.id}
                className={`comic-card comic-card-hover p-5 flex flex-col justify-between gap-4 ${
                  wh.is_enabled ? 'bg-paper' : 'bg-warm/65 opacity-80'
                }`}
              >
                <div className="space-y-3">
                  <div className="flex items-start justify-between gap-2">
                    <div className="min-w-0">
                      <h2 className="font-display font-bold text-lg text-cocoa truncate">
                        {wh.name}
                      </h2>
                      <div className="text-xs font-mono text-latte truncate mt-0.5">{wh.url}</div>
                    </div>
                    <div className="flex items-center gap-1.5 shrink-0">
                      <StampBadge tone={wh.is_enabled ? 'matcha' : 'warm'}>
                        {wh.is_enabled ? '启用' : '暂停'}
                      </StampBadge>
                    </div>
                  </div>

                  <div className="flex flex-wrap gap-1.5">
                    {wh.is_default && (
                      <StampBadge tone="adzuki">
                        <Star className="w-3 h-3" />
                        <span>默认群聊</span>
                      </StampBadge>
                    )}
                    {wh.is_shared && (
                      <StampBadge tone="butter">
                        <Users className="w-3 h-3" />
                        <span>全队共享</span>
                      </StampBadge>
                    )}
                    {wh.has_signing_secret && (
                      <StampBadge tone="matcha">
                        <ShieldCheck className="w-3 h-3" />
                        <span>已启用签名</span>
                      </StampBadge>
                    )}
                    <StampBadge tone="warm">{wh.http_method}</StampBadge>
                    <StampBadge tone="warm">更新于 {formatEpoch(wh.updated_at)}</StampBadge>
                  </div>

                  {testInfo && (
                    <div
                      className={`rounded-xl p-3 border text-xs space-y-1 ${
                        testInfo.ok
                          ? 'bg-matcha-soft border-[#5EAD7A] text-[#265B3B]'
                          : 'bg-rain-soft border-rain text-[#3B5978]'
                      }`}
                    >
                      <div className="font-bold flex items-center gap-1.5">
                        {testInfo.ok ? (
                          <CheckCircle2 className="w-4 h-4" />
                        ) : (
                          <XCircle className="w-4 h-4" />
                        )}
                        <span>
                          测试结果：{testInfo.ok ? '成功' : '失败'} · HTTP {testInfo.http_status} ·{' '}
                          {testInfo.latency_ms}ms
                        </span>
                      </div>
                      {(testInfo.error || testInfo.response_snippet) && (
                        <div className="font-mono text-[11px] break-all opacity-90">
                          {testInfo.error || testInfo.response_snippet}
                        </div>
                      )}
                    </div>
                  )}
                </div>

                <div className="pt-3 border-t-2 border-dashed border-warm flex items-center justify-between gap-2">
                  <ComicButton
                    size="sm"
                    variant="butter"
                    disabled={testingId === wh.id}
                    onClick={() => testMutation.mutate(wh.id)}
                  >
                    <BellRing className={`w-3.5 h-3.5 ${testingId === wh.id ? 'animate-bounce' : ''}`} />
                    <span>{testingId === wh.id ? '发送测试中…' : '发一条测试消息'}</span>
                  </ComicButton>

                  <div className="flex items-center gap-1">
                    <ComicButton size="sm" variant="secondary" onClick={() => openEdit(wh)}>
                      编辑配置
                    </ComicButton>
                    <ComicButton
                      size="sm"
                      variant="ghost"
                      className="text-adzuki-dark hover:bg-adzuki-soft"
                      onClick={() => {
                        if (window.confirm(`确定要删除群推送通道「${wh.name}」吗？`)) {
                          deleteMutation.mutate(wh.id);
                        }
                      }}
                      aria-label={`删除 ${wh.name}`}
                    >
                      <Trash2 className="w-3.5 h-3.5" />
                    </ComicButton>
                  </div>
                </div>
              </div>
            );
          })}
        </div>
      )}

      {/* Create / Edit Channel Modal */}
      <ComicModal
        open={modalOpen}
        onOpenChange={setModalOpen}
        title={editing ? `编辑通道 · ${editing.name}` : '新增群推送通道'}
        subtitle="配置对接 QQ 机器人后端的推送地址与消息格式，队员端仅展示群名称"
        maxWidthClass="max-w-3xl"
      >
        <form
          onSubmit={(e) => {
            e.preventDefault();
            saveMutation.mutate();
          }}
          className="space-y-4"
        >
          {formError && (
            <div className="p-3 rounded-xl bg-adzuki-soft border-2 border-adzuki text-sm text-[#8F2F36]">
              {formError}
            </div>
          )}

          {/* Team sharing switches */}
          <div className="rounded-2xl bg-butter-soft/50 border-2 border-cocoa/80 p-4 space-y-3">
            <PawSwitch
              checked={isShared}
              onCheckedChange={(v) => {
                setIsShared(v);
                if (!v) setIsDefault(false);
              }}
              label="全队共享（推荐开启）"
              description="开启后，所有队员都能把自己的博客绑定到此群聊推送"
            />
            <PawSwitch
              checked={isDefault}
              onCheckedChange={(v) => {
                setIsDefault(v);
                if (v) setIsShared(true);
              }}
              label="设为默认群推送通道"
              description="队员添加博客时默认选中此群聊，无需手动配置"
            />
          </div>

          <div className="grid grid-cols-1 sm:grid-cols-3 gap-3">
            <div className="sm:col-span-2">
              <label className="block text-xs font-bold mb-1">群聊显示名称（队员可见）*</label>
              <input
                required
                className="comic-input w-full text-sm"
                value={name}
                onChange={(e) => setName(e.target.value)}
                placeholder="例如：战队招新交流群"
              />
            </div>
            <div>
              <label className="block text-xs font-bold mb-1">HTTP 方法</label>
              <select
                className="comic-input w-full text-sm font-mono"
                value={httpMethod}
                onChange={(e) => setHttpMethod(e.target.value)}
              >
                <option value="POST">POST</option>
                <option value="PUT">PUT</option>
              </select>
            </div>
          </div>

          <div className="grid grid-cols-1 sm:grid-cols-4 gap-3">
            <div className="sm:col-span-3">
              <label className="block text-xs font-bold mb-1">QQ 机器人后端接收地址（仅管理员可见）*</label>
              <input
                required
                type="url"
                className="comic-input w-full text-sm font-mono"
                value={url}
                onChange={(e) => setUrl(e.target.value)}
                placeholder="http://127.0.0.1:18082/rsscat/webhook"
              />
            </div>
            <div>
              <label className="block text-xs font-bold mb-1">超时 (ms)</label>
              <input
                type="number"
                min={1000}
                max={60000}
                className="comic-input w-full text-sm font-mono"
                value={timeoutMs}
                onChange={(e) => setTimeoutMs(Number(e.target.value) || 10000)}
              />
            </div>
          </div>

          {/* Headers key-value editor */}
          <div className="space-y-2">
            <div className="flex items-center justify-between">
              <label className="text-xs font-bold">自定义请求头（如鉴权 Token，可选）</label>
              <ComicButton
                type="button"
                size="sm"
                variant="secondary"
                onClick={() => setHeaderRows((r) => [...r, { key: '', value: '' }])}
              >
                <Plus className="w-3 h-3" />
                <span>加一行</span>
              </ComicButton>
            </div>
            {headerRows.map((row, idx) => (
              <div key={idx} className="flex items-center gap-2">
                <input
                  className="comic-input flex-1 text-xs font-mono"
                  placeholder="如 Authorization"
                  value={row.key}
                  onChange={(e) =>
                    setHeaderRows((prev) =>
                      prev.map((item, i) => (i === idx ? { ...item, key: e.target.value } : item)),
                    )
                  }
                />
                <input
                  className="comic-input flex-1 text-xs font-mono"
                  placeholder="如 Bearer your-token"
                  value={row.value}
                  onChange={(e) =>
                    setHeaderRows((prev) =>
                      prev.map((item, i) => (i === idx ? { ...item, value: e.target.value } : item)),
                    )
                  }
                />
                <button
                  type="button"
                  onClick={() => setHeaderRows((prev) => prev.filter((_, i) => i !== idx))}
                  className="p-2 rounded-xl border-2 border-cocoa bg-warm hover:bg-adzuki-soft cursor-pointer"
                  aria-label="删除请求头"
                >
                  <X className="w-3.5 h-3.5" />
                </button>
              </div>
            ))}
          </div>

          {/* Body Template */}
          <div className="space-y-2">
            <label className="block text-xs font-bold">推送消息体模板（JSON 或纯文本）*</label>
            <div className="flex flex-wrap gap-1.5">
              {TEMPLATE_VARS.map((v) => (
                <button
                  key={v}
                  type="button"
                  onClick={() => insertVar(v)}
                  className="px-2 py-0.5 rounded-full bg-butter-soft/80 hover:bg-butter border border-cocoa font-mono text-[11px] text-cocoa cursor-pointer"
                >
                  + {v}
                </button>
              ))}
            </div>
            <textarea
              ref={bodyAreaRef}
              required
              rows={8}
              className="comic-input w-full font-mono text-xs"
              value={bodyTemplate}
              onChange={(e) => setBodyTemplate(e.target.value)}
            />
          </div>

          {/* Signing Secret */}
          <div className="rounded-2xl bg-warm/75 border border-latte-light p-4 space-y-2.5">
            <div className="flex items-center justify-between">
              <div className="flex items-center gap-1.5 text-xs font-bold">
                <KeyRound className="w-4 h-4 text-[#B87C10]" />
                <span>请求签名密钥（libqqbot 插件必填，HMAC-SHA256 认证）</span>
              </div>
              {editing?.has_signing_secret && <StampBadge tone="butter">已配置</StampBadge>}
            </div>
            <p className="text-[11px] text-latte leading-relaxed">
              发送时将附带 <code>X-RSSCat-Timestamp</code> 与 <code>X-RSSCat-Signature</code>；对接 <code>botd</code> 的 <code>rsscat_receiver.so</code> 时，请与插件配置中的 <code>signing_secret</code> 保持一致。
            </p>

            {editing ? (
              <div className="flex flex-wrap gap-2 text-xs">
                {(['keep', 'set', 'clear'] as const).map((act) => (
                  <button
                    key={act}
                    type="button"
                    onClick={() => setSecretAction(act)}
                    className={`px-3 py-1 rounded-full border-[1.5px] cursor-pointer ${
                      secretAction === act
                        ? 'bg-adzuki-soft border-adzuki font-bold text-cocoa'
                        : 'bg-paper border-latte-light text-latte'
                    }`}
                  >
                    {act === 'keep' ? '保持现有密钥' : act === 'set' ? '更换新密钥' : '清除密钥'}
                  </button>
                ))}
              </div>
            ) : null}

            {(!editing || secretAction === 'set') && (
              <input
                type="password"
                className="comic-input w-full text-xs font-mono"
                value={signingSecret}
                onChange={(e) => setSigningSecret(e.target.value)}
                placeholder="填入与 botd rsscat_receiver.so 一致的 signing_secret（保存后不再回显）"
              />
            )}
          </div>

          <PawSwitch
            checked={isEnabled}
            onCheckedChange={setIsEnabled}
            label="启用此通道"
            description="关闭后关联博客将暂停向该群推送消息"
          />

          <div className="flex justify-end gap-2.5 pt-2">
            <ComicButton type="button" variant="secondary" onClick={() => setModalOpen(false)}>
              取消
            </ComicButton>
            <ComicButton type="submit" variant="primary" disabled={saveMutation.isPending}>
              <PawPrintIcon className="w-4 h-4" />
              <span>{saveMutation.isPending ? '保存中…' : '保存通道'}</span>
            </ComicButton>
          </div>
        </form>
      </ComicModal>
    </div>
  );
};
