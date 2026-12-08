import React, { useEffect, useMemo, useState } from 'react';
import { useMutation, useQueryClient } from '@tanstack/react-query';
import {
  AlertTriangle,
  CheckCircle2,
  ChevronDown,
  ChevronUp,
  Cpu,
  Eye,
  EyeOff,
  FlaskConical,
  KeyRound,
  Plus,
  RefreshCw,
  Save,
  Server,
  Sparkles,
  Star,
  Trash2,
  XCircle,
} from 'lucide-react';
import { api, ApiError } from '@/api/client';
import type {
  LlmConfigUpdateInput,
  LlmMetadata,
  LlmPresetMode,
  LlmPresetTestResult,
  LlmProtocol,
} from '@/api/types';
import { ComicButton, StampBadge } from '@/components/ui';
import { useMascot } from '@/mascot/MascotContext';

interface HeaderRow {
  id: string;
  key: string;
  value: string;
}

interface ProviderDraft {
  id: string;
  previous_name: string;
  name: string;
  protocol: LlmProtocol;
  base_url: string;
  has_api_key: boolean;
  api_key: string;
  clear_api_key: boolean;
  timeout_ms: number;
  max_retries: number;
  chat_prefer_max_completion_tokens: boolean;
  openrouter_extensions: boolean;
  extra_headers: HeaderRow[];
  expanded: boolean;
  show_advanced: boolean;
  show_key: boolean;
}

interface PresetDraft {
  id: string;
  name: string;
  provider: string;
  model: string;
  mode: LlmPresetMode;
  description: string;
  system_prompt: string;
  user_prompt_template: string;
  max_tokens: number;
  temperature: string;
  reasoning_effort: string;
  max_input_chars: number;
  expanded: boolean;
}

interface ConfigDraft {
  default_abstract_preset: string;
  max_concurrent_requests: number;
  max_calls_per_user_per_hour: number;
  max_calls_per_article: number;
  providers: ProviderDraft[];
  presets: PresetDraft[];
}

const PROTOCOL_OPTIONS: { value: LlmProtocol; label: string; defaultUrl: string }[] = [
  {
    value: 'openai_chat',
    label: 'OpenAI Chat Completions（兼容 DeepSeek / OpenRouter / vLLM / OneAPI）',
    defaultUrl: 'https://api.openai.com/v1',
  },
  {
    value: 'openai_responses',
    label: 'OpenAI Responses API',
    defaultUrl: 'https://api.openai.com/v1',
  },
  {
    value: 'anthropic',
    label: 'Anthropic Messages API（Claude）',
    defaultUrl: 'https://api.anthropic.com',
  },
  {
    value: 'gemini',
    label: 'Google Gemini API',
    defaultUrl: 'https://generativelanguage.googleapis.com',
  },
];

const REASONING_OPTIONS = [
  { value: '', label: '默认（不指定）' },
  { value: 'none', label: 'none' },
  { value: 'minimal', label: 'minimal' },
  { value: 'low', label: 'low' },
  { value: 'medium', label: 'medium' },
  { value: 'high', label: 'high' },
  { value: 'xhigh', label: 'xhigh' },
];

const DEFAULT_TEST_SAMPLE =
  'Rust 1.90 正式发布，带来全新的增量编译优化、异步闭包改进与 Cargo 工作区构建加速，大型项目平均编译耗时降低 22%。';

let uidSeq = 1;
function nextUid(prefix: string): string {
  uidSeq += 1;
  return `${prefix}-${uidSeq}`;
}

function normalizeProtocol(proto: string | undefined): LlmProtocol {
  if (
    proto === 'openai_chat' ||
    proto === 'openai_responses' ||
    proto === 'anthropic' ||
    proto === 'gemini'
  ) {
    return proto;
  }
  return 'openai_chat';
}

function normalizeMode(mode: string | undefined): LlmPresetMode {
  return mode === 'bool' ? 'bool' : 'text';
}

function fromServerMetadata(llm: LlmMetadata): ConfigDraft {
  return {
    default_abstract_preset: llm.default_abstract_preset ?? '',
    max_concurrent_requests: llm.max_concurrent_requests ?? 8,
    max_calls_per_user_per_hour: llm.max_calls_per_user_per_hour ?? 120,
    max_calls_per_article: llm.max_calls_per_article ?? 3,
    providers: (llm.providers ?? []).map((p) => ({
      id: nextUid('prov'),
      previous_name: p.name,
      name: p.name,
      protocol: normalizeProtocol(p.protocol),
      base_url: p.base_url,
      has_api_key: p.has_api_key,
      api_key: '',
      clear_api_key: false,
      timeout_ms: p.timeout_ms ?? 60000,
      max_retries: p.max_retries ?? 2,
      chat_prefer_max_completion_tokens: p.chat_prefer_max_completion_tokens ?? true,
      openrouter_extensions: p.openrouter_extensions ?? false,
      extra_headers: Object.entries(p.extra_headers ?? {}).map(([key, value]) => ({
        id: nextUid('hdr'),
        key,
        value,
      })),
      expanded: false,
      show_advanced: false,
      show_key: false,
    })),
    presets: (llm.presets ?? []).map((pr) => ({
      id: nextUid('preset'),
      name: pr.name,
      provider: pr.provider ?? '',
      model: pr.model ?? '',
      mode: normalizeMode(pr.mode),
      description: pr.description ?? '',
      system_prompt: pr.system_prompt ?? '',
      user_prompt_template: pr.user_prompt_template ?? '',
      max_tokens: pr.max_tokens ?? 300,
      temperature:
        pr.temperature !== undefined && pr.temperature !== null ? String(pr.temperature) : '',
      reasoning_effort: pr.reasoning_effort ?? '',
      max_input_chars: pr.max_input_chars ?? 16000,
      expanded: false,
    })),
  };
}

function buildUpdatePayload(draft: ConfigDraft): {
  payload?: LlmConfigUpdateInput;
  error?: string;
} {
  const identRe = /^[A-Za-z0-9_.-]{1,64}$/;
  const provNames = new Set<string>();
  const providers: LlmConfigUpdateInput['providers'] = [];

  for (const p of draft.providers) {
    const name = p.name.trim();
    if (!identRe.test(name)) {
      return {
        error: `服务节点名称「${name || '(空)'}」不合法：请使用 1-64 位字母、数字、下划线、短横线或点`,
      };
    }
    if (provNames.has(name)) {
      return { error: `存在重复的服务节点名称「${name}」` };
    }
    provNames.add(name);

    const baseUrl = p.base_url.trim();
    if (!/^https?:\/\/\S+$/i.test(baseUrl)) {
      return { error: `服务节点「${name}」的 Base URL 必须以 http:// 或 https:// 开头` };
    }

    const extra_headers: Record<string, string> = {};
    for (const row of p.extra_headers) {
      const k = row.key.trim();
      if (!k) continue;
      extra_headers[k] = row.value;
    }

    providers.push({
      name,
      previous_name: p.previous_name || undefined,
      protocol: p.protocol,
      base_url: baseUrl,
      api_key: p.clear_api_key ? '' : p.api_key,
      clear_api_key: p.clear_api_key,
      timeout_ms: Math.max(1000, Number(p.timeout_ms) || 60000),
      max_retries: Math.max(0, Math.min(10, Number(p.max_retries) || 0)),
      chat_prefer_max_completion_tokens: p.chat_prefer_max_completion_tokens,
      openrouter_extensions: p.openrouter_extensions,
      extra_headers,
    });
  }

  const presetNames = new Set<string>();
  const presets: LlmConfigUpdateInput['presets'] = [];
  for (const pr of draft.presets) {
    const name = pr.name.trim();
    if (!identRe.test(name)) {
      return {
        error: `预设名称「${name || '(空)'}」不合法：请使用 1-64 位字母、数字、下划线、短横线或点`,
      };
    }
    if (presetNames.has(name)) {
      return { error: `存在重复的预设名称「${name}」` };
    }
    presetNames.add(name);

    const provider = pr.provider.trim();
    if (!provider || !provNames.has(provider)) {
      return { error: `预设「${name}」选择了不存在的服务节点「${provider || '(未选择)'}」` };
    }
    const model = pr.model.trim();
    if (!model) {
      return { error: `预设「${name}」尚未填写模型名称` };
    }

    let temperature: number | null = null;
    if (pr.temperature.trim() !== '') {
      const parsed = Number(pr.temperature);
      if (Number.isNaN(parsed) || parsed < 0 || parsed > 2) {
        return { error: `预设「${name}」的 Temperature 必须是 0 到 2 之间的数字` };
      }
      temperature = parsed;
    }

    presets.push({
      name,
      provider,
      model,
      mode: pr.mode,
      description: pr.description.trim(),
      system_prompt: pr.system_prompt,
      user_prompt_template: pr.user_prompt_template,
      max_tokens: Math.max(1, Number(pr.max_tokens) || 300),
      temperature,
      reasoning_effort: pr.reasoning_effort.trim(),
      max_input_chars: Math.max(64, Number(pr.max_input_chars) || 16000),
    });
  }

  let defaultPreset = draft.default_abstract_preset.trim();
  if (presets.length === 0) {
    defaultPreset = '';
  } else if (defaultPreset) {
    const target = presets.find((p) => p.name === defaultPreset);
    if (!target) {
      return { error: `默认摘要预设「${defaultPreset}」不在预设列表中` };
    }
    if (target.mode !== 'text') {
      return { error: `默认摘要预设「${defaultPreset}」必须是 text（文本摘要）模式` };
    }
  }

  return {
    payload: {
      default_abstract_preset: defaultPreset,
      max_concurrent_requests: Math.max(1, Math.min(128, Number(draft.max_concurrent_requests) || 8)),
      max_calls_per_user_per_hour: Math.max(
        0,
        Number(draft.max_calls_per_user_per_hour) || 0,
      ),
      max_calls_per_article: Math.max(1, Math.min(50, Number(draft.max_calls_per_article) || 3)),
      providers,
      presets,
    },
  };
}

interface AdminLlmConfigCardProps {
  llm: LlmMetadata | undefined;
  isLoading: boolean;
}

export const AdminLlmConfigCard: React.FC<AdminLlmConfigCardProps> = ({ llm, isLoading }) => {
  const { say } = useMascot();
  const queryClient = useQueryClient();

  const [draft, setDraft] = useState<ConfigDraft>({
    default_abstract_preset: '',
    max_concurrent_requests: 8,
    max_calls_per_user_per_hour: 120,
    max_calls_per_article: 3,
    providers: [],
    presets: [],
  });
  const [dirty, setDirty] = useState(false);
  const [formError, setFormError] = useState<string | null>(null);

  const [testingPreset, setTestingPreset] = useState<string | null>(null);
  const [testSample, setTestSample] = useState(DEFAULT_TEST_SAMPLE);
  const [testResults, setTestResults] = useState<Record<string, LlmPresetTestResult>>({});

  useEffect(() => {
    if (llm && !dirty) {
      setDraft(fromServerMetadata(llm));
    }
  }, [llm, dirty]);

  const savedPresetNames = useMemo(
    () => new Set((llm?.presets ?? []).map((p) => p.name)),
    [llm],
  );

  const textPresetOptions = useMemo(
    () => draft.presets.filter((p) => p.mode === 'text' && p.name.trim().length > 0),
    [draft.presets],
  );

  const providerNames = useMemo(
    () => draft.providers.map((p) => p.name.trim()).filter(Boolean),
    [draft.providers],
  );

  const saveMutation = useMutation({
    mutationFn: (payload: LlmConfigUpdateInput) => api.adminUpdateLlm(payload),
    onSuccess: (res) => {
      setFormError(null);
      setDirty(false);
      setDraft(fromServerMetadata(res.llm));
      queryClient.setQueryData(['admin-llm'], res.llm);
      queryClient.invalidateQueries({ queryKey: ['admin-llm'] });
      queryClient.invalidateQueries({ queryKey: ['dsl-reference'] });
      queryClient.invalidateQueries({ queryKey: ['admin-audit'] });
      queryClient.invalidateQueries({ queryKey: ['me'] });
      say(
        'happy',
        `LLM 配置已加密保存至数据库并热生效！当前 ${res.llm.providers?.length ?? 0} 个节点、${res.llm.presets.length} 个预设。`,
        5500,
      );
    },
    onError: (err) => {
      const msg = err instanceof ApiError ? err.message : '保存 LLM 配置失败';
      setFormError(msg);
      say('angry', msg, 6000);
    },
  });

  const reloadMutation = useMutation({
    mutationFn: () => api.adminReloadLlm(),
    onSuccess: (res) => {
      setFormError(null);
      setDirty(false);
      setDraft(fromServerMetadata(res.llm));
      queryClient.setQueryData(['admin-llm'], res.llm);
      queryClient.invalidateQueries({ queryKey: ['admin-llm'] });
      queryClient.invalidateQueries({ queryKey: ['dsl-reference'] });
      queryClient.invalidateQueries({ queryKey: ['admin-audit'] });
      say('happy', `LLM 配置已重新加载，当前可用 ${res.llm.presets.length} 个预设。`, 4500);
    },
    onError: (err) => {
      const msg = err instanceof ApiError ? err.message : '重载配置失败';
      setFormError(msg);
      say('wet', msg, 6000);
    },
  });

  const testPresetMutation = useMutation({
    mutationFn: (args: { preset: string; text: string }) => api.adminTestLlmPreset(args),
    onSuccess: (res) => {
      setTestResults((prev) => ({ ...prev, [res.preset]: res }));
      if (res.ok) {
        say('happy', `预设「${res.preset}」测试通过（${res.latency_ms ?? 0}ms）！`, 4500);
      } else {
        say('wet', `预设「${res.preset}」测试失败：${res.error ?? '未知错误'}`, 6000);
      }
    },
    onError: (err, vars) => {
      const msg = err instanceof ApiError ? err.message : '测试请求失败';
      setTestResults((prev) => ({
        ...prev,
        [vars.preset]: { ok: false, preset: vars.preset, error: msg },
      }));
      say('angry', msg, 5500);
    },
  });

  const mutateDraft = (updater: (prev: ConfigDraft) => ConfigDraft) => {
    setFormError(null);
    setDirty(true);
    setDraft(updater);
  };

  const applyStarterTemplate = () => {
    mutateDraft((prev) => ({
      ...prev,
      default_abstract_preset: 'default',
      providers: [
        {
          id: nextUid('prov'),
          previous_name: '',
          name: 'openai',
          protocol: 'openai_chat',
          base_url: 'https://api.openai.com/v1',
          has_api_key: false,
          api_key: '',
          clear_api_key: false,
          timeout_ms: 60000,
          max_retries: 2,
          chat_prefer_max_completion_tokens: true,
          openrouter_extensions: false,
          extra_headers: [],
          expanded: true,
          show_advanced: false,
          show_key: false,
        },
      ],
      presets: [
        {
          id: nextUid('preset'),
          name: 'default',
          provider: 'openai',
          model: 'gpt-4o-mini',
          mode: 'text',
          description: '中文简洁摘要（供群推送简介使用）',
          system_prompt:
            '请用简洁准确的中文总结这篇技术文章的核心结论与要点，控制在 180 字以内，不要输出 Markdown 标题或多余前缀。',
          user_prompt_template: '',
          max_tokens: 300,
          temperature: '0.2',
          reasoning_effort: '',
          max_input_chars: 16000,
          expanded: true,
        },
        {
          id: nextUid('preset'),
          name: 'security',
          provider: 'openai',
          model: 'gpt-4o-mini',
          mode: 'bool',
          description: '判断文章是否与 CTF / 安全研究 / 漏洞分析相关',
          system_prompt:
            '判断下面这篇文章是否与网络安全、CTF Writeup、漏洞分析或二进制安全相关。只回答 true 或 false，不要输出其他任何字符。',
          user_prompt_template: '',
          max_tokens: 16,
          temperature: '0',
          reasoning_effort: '',
          max_input_chars: 8000,
          expanded: false,
        },
      ],
    }));
  };

  const addProvider = () => {
    const idx = draft.providers.length + 1;
    const baseName = idx === 1 ? 'openai' : `provider_${idx}`;
    mutateDraft((prev) => ({
      ...prev,
      providers: [
        ...prev.providers,
        {
          id: nextUid('prov'),
          previous_name: '',
          name: baseName,
          protocol: 'openai_chat',
          base_url: 'https://api.openai.com/v1',
          has_api_key: false,
          api_key: '',
          clear_api_key: false,
          timeout_ms: 60000,
          max_retries: 2,
          chat_prefer_max_completion_tokens: true,
          openrouter_extensions: false,
          extra_headers: [],
          expanded: true,
          show_advanced: false,
          show_key: false,
        },
      ],
    }));
  };

  const updateProvider = (id: string, patch: Partial<ProviderDraft>) => {
    mutateDraft((prev) => {
      const target = prev.providers.find((p) => p.id === id);
      const oldName = target?.name;
      const nextName = patch.name !== undefined ? patch.name : oldName;

      const providers = prev.providers.map((p) => (p.id === id ? { ...p, ...patch } : p));
      // Keep presets referencing this provider synced when provider is renamed
      const presets =
        oldName && nextName !== undefined && oldName !== nextName
          ? prev.presets.map((pr) =>
              pr.provider === oldName ? { ...pr, provider: nextName } : pr,
            )
          : prev.presets;

      return { ...prev, providers, presets };
    });
  };

  const removeProvider = (id: string) => {
    mutateDraft((prev) => ({
      ...prev,
      providers: prev.providers.filter((p) => p.id !== id),
    }));
  };

  const addPreset = (mode: LlmPresetMode) => {
    const defaultProvider = providerNames[0] ?? '';
    const existingNames = new Set(draft.presets.map((p) => p.name));
    let candidate = mode === 'text' ? 'default' : 'filter';
    let suffix = 2;
    while (existingNames.has(candidate)) {
      candidate = `${mode === 'text' ? 'summary' : 'filter'}_${suffix}`;
      suffix += 1;
    }

    mutateDraft((prev) => {
      const shouldSetDefault = mode === 'text' && !prev.default_abstract_preset;
      return {
        ...prev,
        default_abstract_preset: shouldSetDefault ? candidate : prev.default_abstract_preset,
        presets: [
          ...prev.presets,
          {
            id: nextUid('preset'),
            name: candidate,
            provider: defaultProvider,
            model: '',
            mode,
            description:
              mode === 'text' ? '中文文章摘要' : '判断文章是否命中筛选条件（返回 true / false）',
            system_prompt:
              mode === 'text'
                ? '请用简洁准确的中文总结文章的核心内容与要点，控制在 200 字以内。'
                : '判断下面的文章是否符合筛选要求，只回答 true 或 false。',
            user_prompt_template: '',
            max_tokens: mode === 'text' ? 300 : 16,
            temperature: mode === 'text' ? '0.2' : '0',
            reasoning_effort: '',
            max_input_chars: mode === 'text' ? 16000 : 8000,
            expanded: true,
          },
        ],
      };
    });
  };

  const updatePreset = (id: string, patch: Partial<PresetDraft>) => {
    mutateDraft((prev) => {
      const target = prev.presets.find((p) => p.id === id);
      const oldName = target?.name;
      const nextName = patch.name !== undefined ? patch.name : oldName;
      const nextMode = patch.mode ?? target?.mode;

      let nextDefault = prev.default_abstract_preset;
      if (oldName && prev.default_abstract_preset === oldName) {
        if (nextMode === 'bool') {
          nextDefault = '';
        } else if (nextName !== undefined) {
          nextDefault = nextName;
        }
      }

      return {
        ...prev,
        default_abstract_preset: nextDefault,
        presets: prev.presets.map((p) => (p.id === id ? { ...p, ...patch } : p)),
      };
    });
  };

  const removePreset = (id: string) => {
    mutateDraft((prev) => {
      const target = prev.presets.find((p) => p.id === id);
      const remaining = prev.presets.filter((p) => p.id !== id);
      const nextDefault =
        target && prev.default_abstract_preset === target.name ? '' : prev.default_abstract_preset;
      return {
        ...prev,
        default_abstract_preset: nextDefault,
        presets: remaining,
      };
    });
  };

  const handleSave = () => {
    const { payload, error } = buildUpdatePayload(draft);
    if (error || !payload) {
      setFormError(error ?? '配置校验失败');
      return;
    }
    setFormError(null);
    saveMutation.mutate(payload);
  };

  const sourceBadge = () => {
    const src = llm?.source;
    if (src === 'database') {
      return <StampBadge tone="matcha">数据库持久化 · 热生效</StampBadge>;
    }
    if (src === 'config') {
      return <StampBadge tone="butter">来自 config.toml（保存后将存入数据库）</StampBadge>;
    }
    return <StampBadge tone="warm">尚未配置</StampBadge>;
  };

  return (
    <section className="comic-card bg-paper p-5 space-y-5" data-testid="admin-llm-section">
      {/* Header */}
      <div className="flex flex-col lg:flex-row lg:items-center justify-between gap-3">
        <div className="space-y-1">
          <div className="flex flex-wrap items-center gap-2">
            <h2 className="font-display font-bold text-lg flex items-center gap-2">
              <Cpu className="w-5 h-5 text-[#B87C10]" />
              <span>LLM 摘要与过滤服务配置</span>
            </h2>
            {llm && sourceBadge()}
            {dirty && <StampBadge tone="adzuki">有未保存更改</StampBadge>}
          </div>
          <p className="text-xs text-latte">
            直接在此配置大模型服务节点与预设，API Key 使用 AES-256-GCM 加密保存在 SQLite 中，保存后立即热生效，无需编辑{' '}
            <code className="font-mono">config.toml</code> 或重启服务。
          </p>
        </div>

        <div className="flex flex-wrap items-center gap-2 shrink-0">
          {draft.providers.length === 0 && draft.presets.length === 0 && (
            <ComicButton
              type="button"
              size="sm"
              variant="butter"
              onClick={applyStarterTemplate}
            >
              <Sparkles className="w-3.5 h-3.5" />
              <span>一键填入常用模板</span>
            </ComicButton>
          )}
          <ComicButton
            type="button"
            size="sm"
            variant="secondary"
            disabled={reloadMutation.isPending}
            onClick={() => {
              if (dirty && llm) {
                setDraft(fromServerMetadata(llm));
                setDirty(false);
                setFormError(null);
                say('happy', '已还原为当前生效的配置。', 3500);
              } else {
                reloadMutation.mutate();
              }
            }}
          >
            <RefreshCw className={`w-3.5 h-3.5 ${reloadMutation.isPending ? 'animate-spin' : ''}`} />
            <span>{dirty ? '放弃更改' : '重新加载'}</span>
          </ComicButton>
          <ComicButton
            type="button"
            size="sm"
            variant="primary"
            disabled={saveMutation.isPending || isLoading}
            onClick={handleSave}
          >
            <Save className="w-3.5 h-3.5" />
            <span>{saveMutation.isPending ? '保存中…' : '保存并生效'}</span>
          </ComicButton>
        </div>
      </div>

      {/* Validation / API Error Banner */}
      {formError && (
        <div
          role="alert"
          className="rounded-2xl border-2 border-adzuki bg-adzuki-soft/40 px-4 py-3 text-xs text-cocoa flex items-start gap-2"
        >
          <AlertTriangle className="w-4 h-4 text-adzuki shrink-0 mt-0.5" />
          <div className="space-y-0.5">
            <div className="font-bold text-adzuki">配置保存失败</div>
            <div>{formError}</div>
          </div>
        </div>
      )}

      {/* Global Settings */}
      <div className="rounded-2xl border-2 border-latte-light bg-cream/60 p-4 space-y-3">
        <div className="text-xs font-bold text-cocoa">全局默认与配额</div>
        <div className="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-4 gap-3 text-xs">
          <label className="space-y-1">
            <span className="font-bold text-latte block">默认摘要预设（供 llm_abstract() 使用）</span>
            <select
              aria-label="默认摘要预设"
              value={draft.default_abstract_preset}
              onChange={(e) =>
                mutateDraft((prev) => ({ ...prev, default_abstract_preset: e.target.value }))
              }
              className="comic-input w-full text-xs"
            >
              <option value="">（无默认预设）</option>
              {textPresetOptions.map((p) => (
                <option key={p.id} value={p.name}>
                  {p.name}
                  {p.model ? ` (${p.model})` : ''}
                </option>
              ))}
            </select>
          </label>

          <label className="space-y-1">
            <span className="font-bold text-latte block">全局最大并发请求</span>
            <input
              type="number"
              min={1}
              max={128}
              aria-label="全局最大并发请求"
              value={draft.max_concurrent_requests}
              onChange={(e) =>
                mutateDraft((prev) => ({
                  ...prev,
                  max_concurrent_requests: Number(e.target.value),
                }))
              }
              className="comic-input w-full text-xs font-mono"
            />
          </label>

          <label className="space-y-1">
            <span className="font-bold text-latte block">单用户每小时配额（0=不限）</span>
            <input
              type="number"
              min={0}
              max={100000}
              aria-label="单用户每小时配额"
              value={draft.max_calls_per_user_per_hour}
              onChange={(e) =>
                mutateDraft((prev) => ({
                  ...prev,
                  max_calls_per_user_per_hour: Number(e.target.value),
                }))
              }
              className="comic-input w-full text-xs font-mono"
            />
          </label>

          <label className="space-y-1">
            <span className="font-bold text-latte block">单篇文章最多调用次数</span>
            <input
              type="number"
              min={1}
              max={50}
              aria-label="单篇文章最多调用次数"
              value={draft.max_calls_per_article}
              onChange={(e) =>
                mutateDraft((prev) => ({
                  ...prev,
                  max_calls_per_article: Number(e.target.value),
                }))
              }
              className="comic-input w-full text-xs font-mono"
            />
          </label>
        </div>
      </div>

      {/* Providers Section */}
      <div className="space-y-3">
        <div className="flex items-center justify-between gap-2">
          <h3 className="font-display font-bold text-sm text-cocoa flex items-center gap-1.5">
            <Server className="w-4 h-4 text-adzuki" />
            <span>服务节点（Providers · {draft.providers.length}）</span>
          </h3>
          <ComicButton type="button" size="sm" variant="secondary" onClick={addProvider}>
            <Plus className="w-3.5 h-3.5" />
            <span>添加服务节点</span>
          </ComicButton>
        </div>

        {draft.providers.length === 0 ? (
          <div className="rounded-2xl border border-dashed border-latte-light bg-cream/40 p-4 text-xs text-latte text-center">
            尚未添加任何 LLM 服务节点。点击右上角「添加服务节点」或「一键填入常用模板」开始配置。
          </div>
        ) : (
          <div className="space-y-3">
            {draft.providers.map((p) => {
              const referencingPresets = draft.presets.filter((pr) => pr.provider === p.name);
              const willHaveKey = p.clear_api_key
                ? false
                : p.api_key.length > 0 || p.has_api_key;
              return (
                <div
                  key={p.id}
                  className="rounded-2xl border-2 border-latte-light bg-cream/70 p-3.5 space-y-3 text-xs"
                >
                  {/* Summary Header */}
                  <div className="flex flex-wrap items-center justify-between gap-2">
                    <div className="flex flex-wrap items-center gap-2 min-w-0">
                      <span className="font-mono font-bold text-sm text-cocoa">
                        {p.name || '(未命名节点)'}
                      </span>
                      <StampBadge tone="warm">{p.protocol}</StampBadge>
                      <StampBadge tone={willHaveKey ? 'matcha' : 'rain'}>
                        <KeyRound className="w-3 h-3 mr-1 inline" />
                        {p.clear_api_key
                          ? '保存后清空密钥'
                          : p.api_key
                            ? '待保存新密钥'
                            : p.has_api_key
                              ? '密钥已加密保存'
                              : '未配置密钥'}
                      </StampBadge>
                      {p.base_url && (
                        <span className="font-mono text-[11px] text-latte truncate max-w-xs">
                          {p.base_url}
                        </span>
                      )}
                    </div>
                    <div className="flex items-center gap-1.5">
                      <ComicButton
                        type="button"
                        size="sm"
                        variant="secondary"
                        onClick={() => updateProvider(p.id, { expanded: !p.expanded })}
                      >
                        {p.expanded ? (
                          <>
                            <ChevronUp className="w-3.5 h-3.5" />
                            <span>收起</span>
                          </>
                        ) : (
                          <>
                            <ChevronDown className="w-3.5 h-3.5" />
                            <span>编辑</span>
                          </>
                        )}
                      </ComicButton>
                      <ComicButton
                        type="button"
                        size="sm"
                        variant="danger"
                        title={
                          referencingPresets.length > 0
                            ? `仍有 ${referencingPresets.length} 个预设引用此节点`
                            : '删除服务节点'
                        }
                        onClick={() => removeProvider(p.id)}
                      >
                        <Trash2 className="w-3.5 h-3.5" />
                      </ComicButton>
                    </div>
                  </div>

                  {p.expanded && (
                    <div className="pt-3 border-t border-latte-light/70 space-y-3">
                      <div className="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-3 gap-3">
                        <label className="space-y-1">
                          <span className="font-bold text-latte block">节点标识（英文/数字）</span>
                          <input
                            value={p.name}
                            onChange={(e) => updateProvider(p.id, { name: e.target.value })}
                            placeholder="例如 openai / deepseek / openrouter"
                            className="comic-input w-full text-xs font-mono"
                          />
                        </label>

                        <label className="space-y-1 sm:col-span-2">
                          <span className="font-bold text-latte block">API 协议</span>
                          <select
                            value={p.protocol}
                            onChange={(e) => {
                              const nextProto = e.target.value as LlmProtocol;
                              const opt = PROTOCOL_OPTIONS.find((o) => o.value === nextProto);
                              const prevOpt = PROTOCOL_OPTIONS.find((o) => o.value === p.protocol);
                              const shouldReplaceUrl =
                                !p.base_url.trim() ||
                                (prevOpt && p.base_url.trim() === prevOpt.defaultUrl);
                              updateProvider(p.id, {
                                protocol: nextProto,
                                ...(shouldReplaceUrl && opt ? { base_url: opt.defaultUrl } : {}),
                              });
                            }}
                            className="comic-input w-full text-xs"
                          >
                            {PROTOCOL_OPTIONS.map((opt) => (
                              <option key={opt.value} value={opt.value}>
                                {opt.label}
                              </option>
                            ))}
                          </select>
                        </label>

                        <label className="space-y-1 sm:col-span-2">
                          <span className="font-bold text-latte block">Base URL</span>
                          <input
                            value={p.base_url}
                            onChange={(e) => updateProvider(p.id, { base_url: e.target.value })}
                            placeholder="https://api.openai.com/v1"
                            className="comic-input w-full text-xs font-mono"
                          />
                        </label>

                        <div className="grid grid-cols-2 gap-2">
                          <label className="space-y-1">
                            <span className="font-bold text-latte block">超时 (ms)</span>
                            <input
                              type="number"
                              min={1000}
                              max={600000}
                              value={p.timeout_ms}
                              onChange={(e) =>
                                updateProvider(p.id, { timeout_ms: Number(e.target.value) })
                              }
                              className="comic-input w-full text-xs font-mono"
                            />
                          </label>
                          <label className="space-y-1">
                            <span className="font-bold text-latte block">重试次数</span>
                            <input
                              type="number"
                              min={0}
                              max={10}
                              value={p.max_retries}
                              onChange={(e) =>
                                updateProvider(p.id, { max_retries: Number(e.target.value) })
                              }
                              className="comic-input w-full text-xs font-mono"
                            />
                          </label>
                        </div>
                      </div>

                      {/* API Key input */}
                      <div className="space-y-1.5">
                        <div className="flex flex-wrap items-center justify-between gap-2">
                          <span className="font-bold text-latte">
                            API Key（AES-256-GCM 加密存储，接口不回显明文）
                          </span>
                          {p.has_api_key && (
                            <label className="inline-flex items-center gap-1.5 text-[11px] text-adzuki cursor-pointer select-none">
                              <input
                                type="checkbox"
                                checked={p.clear_api_key}
                                onChange={(e) =>
                                  updateProvider(p.id, {
                                    clear_api_key: e.target.checked,
                                    ...(e.target.checked ? { api_key: '' } : {}),
                                  })
                                }
                              />
                              <span>保存时清空已有密钥</span>
                            </label>
                          )}
                        </div>
                        <div className="relative">
                          <input
                            type={p.show_key ? 'text' : 'password'}
                            disabled={p.clear_api_key}
                            value={p.api_key}
                            autoComplete="new-password"
                            onChange={(e) =>
                              updateProvider(p.id, {
                                api_key: e.target.value,
                                clear_api_key: false,
                              })
                            }
                            placeholder={
                              p.has_api_key
                                ? '已加密保存，留空保持不变；输入新密钥即可替换'
                                : '请输入 API Key（本地 Ollama 等免鉴权节点可留空）'
                            }
                            className="comic-input w-full pr-9 text-xs font-mono disabled:opacity-50"
                          />
                          <button
                            type="button"
                            aria-label={p.show_key ? '隐藏密钥' : '显示密钥'}
                            onClick={() => updateProvider(p.id, { show_key: !p.show_key })}
                            className="absolute right-2.5 top-1/2 -translate-y-1/2 text-latte hover:text-cocoa"
                          >
                            {p.show_key ? (
                              <EyeOff className="w-4 h-4" />
                            ) : (
                              <Eye className="w-4 h-4" />
                            )}
                          </button>
                        </div>
                      </div>

                      {/* Advanced provider options */}
                      <div className="space-y-2">
                        <button
                          type="button"
                          onClick={() =>
                            updateProvider(p.id, { show_advanced: !p.show_advanced })
                          }
                          className="text-[11px] font-bold text-latte hover:text-cocoa inline-flex items-center gap-1"
                        >
                          {p.show_advanced ? (
                            <ChevronUp className="w-3.5 h-3.5" />
                          ) : (
                            <ChevronDown className="w-3.5 h-3.5" />
                          )}
                          <span>高级协议选项与自定义请求头（{p.extra_headers.length}）</span>
                        </button>

                        {p.show_advanced && (
                          <div className="rounded-xl border border-latte-light/80 bg-paper p-3 space-y-3">
                            <div className="flex flex-wrap gap-4">
                              <label className="inline-flex items-center gap-1.5 cursor-pointer">
                                <input
                                  type="checkbox"
                                  checked={p.chat_prefer_max_completion_tokens}
                                  onChange={(e) =>
                                    updateProvider(p.id, {
                                      chat_prefer_max_completion_tokens: e.target.checked,
                                    })
                                  }
                                />
                                <span>Chat 协议优先使用 max_completion_tokens</span>
                              </label>
                              <label className="inline-flex items-center gap-1.5 cursor-pointer">
                                <input
                                  type="checkbox"
                                  checked={p.openrouter_extensions}
                                  onChange={(e) =>
                                    updateProvider(p.id, {
                                      openrouter_extensions: e.target.checked,
                                    })
                                  }
                                />
                                <span>启用 OpenRouter 扩展参数</span>
                              </label>
                            </div>

                            <div className="space-y-1.5">
                              <div className="flex items-center justify-between">
                                <span className="font-bold text-latte">自定义 HTTP Headers</span>
                                <ComicButton
                                  type="button"
                                  size="sm"
                                  variant="secondary"
                                  onClick={() =>
                                    updateProvider(p.id, {
                                      extra_headers: [
                                        ...p.extra_headers,
                                        { id: nextUid('hdr'), key: '', value: '' },
                                      ],
                                    })
                                  }
                                >
                                  <Plus className="w-3 h-3" />
                                  <span>添加 Header</span>
                                </ComicButton>
                              </div>
                              {p.extra_headers.map((h) => (
                                <div key={h.id} className="flex items-center gap-2">
                                  <input
                                    value={h.key}
                                    placeholder="Header 名（如 HTTP-Referer）"
                                    onChange={(e) =>
                                      updateProvider(p.id, {
                                        extra_headers: p.extra_headers.map((row) =>
                                          row.id === h.id ? { ...row, key: e.target.value } : row,
                                        ),
                                      })
                                    }
                                    className="comic-input flex-1 text-xs font-mono"
                                  />
                                  <input
                                    value={h.value}
                                    placeholder="Header 值"
                                    onChange={(e) =>
                                      updateProvider(p.id, {
                                        extra_headers: p.extra_headers.map((row) =>
                                          row.id === h.id
                                            ? { ...row, value: e.target.value }
                                            : row,
                                        ),
                                      })
                                    }
                                    className="comic-input flex-1 text-xs font-mono"
                                  />
                                  <ComicButton
                                    type="button"
                                    size="sm"
                                    variant="danger"
                                    onClick={() =>
                                      updateProvider(p.id, {
                                        extra_headers: p.extra_headers.filter(
                                          (row) => row.id !== h.id,
                                        ),
                                      })
                                    }
                                  >
                                    <Trash2 className="w-3 h-3" />
                                  </ComicButton>
                                </div>
                              ))}
                            </div>
                          </div>
                        )}
                      </div>
                    </div>
                  )}
                </div>
              );
            })}
          </div>
        )}
      </div>

      {/* Presets Section */}
      <div className="space-y-3">
        <div className="flex flex-wrap items-center justify-between gap-2">
          <h3 className="font-display font-bold text-sm text-cocoa flex items-center gap-1.5">
            <Sparkles className="w-4 h-4 text-[#B87C10]" />
            <span>模型预设（Presets · {draft.presets.length}）</span>
          </h3>
          <div className="flex flex-wrap gap-2">
            <ComicButton
              type="button"
              size="sm"
              variant="secondary"
              disabled={providerNames.length === 0}
              onClick={() => addPreset('text')}
            >
              <Plus className="w-3.5 h-3.5" />
              <span>添加摘要预设 (text)</span>
            </ComicButton>
            <ComicButton
              type="button"
              size="sm"
              variant="secondary"
              disabled={providerNames.length === 0}
              onClick={() => addPreset('bool')}
            >
              <Plus className="w-3.5 h-3.5" />
              <span>添加过滤预设 (bool)</span>
            </ComicButton>
          </div>
        </div>

        {draft.presets.length === 0 ? (
          <div className="rounded-2xl border border-dashed border-latte-light bg-cream/40 p-4 text-xs text-latte text-center">
            {providerNames.length === 0
              ? '请先在上方添加至少一个服务节点，然后再添加摘要或过滤预设。'
              : '尚未添加预设。添加 text 预设即可使用 llm_abstract()，添加 bool 预设即可使用 llm_match()。'}
          </div>
        ) : (
          <div className="space-y-3">
            {draft.presets.map((pr) => {
              const isDefault =
                pr.mode === 'text' &&
                draft.default_abstract_preset !== '' &&
                draft.default_abstract_preset === pr.name;
              const canLiveTest = !dirty && savedPresetNames.has(pr.name);
              const testRes = testResults[pr.name];
              const isTestingThis = testingPreset === pr.name;

              return (
                <div
                  key={pr.id}
                  className="rounded-2xl border-2 border-latte-light bg-cream/70 p-3.5 space-y-3 text-xs"
                >
                  {/* Preset Summary Header */}
                  <div className="flex flex-wrap items-center justify-between gap-2">
                    <div className="flex flex-wrap items-center gap-2 min-w-0">
                      <span className="font-mono font-bold text-sm text-cocoa">
                        {pr.name || '(未命名预设)'}
                      </span>
                      <StampBadge tone={pr.mode === 'text' ? 'matcha' : 'butter'}>
                        {pr.mode === 'text' ? '摘要 text' : '过滤 bool'}
                      </StampBadge>
                      {isDefault && <StampBadge tone="adzuki">默认摘要</StampBadge>}
                      {pr.provider && <StampBadge tone="warm">{pr.provider}</StampBadge>}
                      {pr.model && (
                        <span className="font-mono text-[11px] text-latte">{pr.model}</span>
                      )}
                    </div>

                    <div className="flex flex-wrap items-center gap-1.5">
                      {pr.mode === 'text' && !isDefault && pr.name.trim() && (
                        <ComicButton
                          type="button"
                          size="sm"
                          variant="butter"
                          onClick={() =>
                            mutateDraft((prev) => ({
                              ...prev,
                              default_abstract_preset: pr.name.trim(),
                            }))
                          }
                        >
                          <Star className="w-3.5 h-3.5" />
                          <span>设为默认</span>
                        </ComicButton>
                      )}
                      <ComicButton
                        type="button"
                        size="sm"
                        variant="secondary"
                        disabled={!canLiveTest}
                        title={
                          canLiveTest
                            ? '调用当前已保存的预设测试连通性与提示词效果'
                            : '请先点击右上角「保存并生效」后再测试'
                        }
                        onClick={() => setTestingPreset(isTestingThis ? null : pr.name)}
                      >
                        <FlaskConical className="w-3.5 h-3.5" />
                        <span>测试</span>
                      </ComicButton>
                      <ComicButton
                        type="button"
                        size="sm"
                        variant="secondary"
                        onClick={() => updatePreset(pr.id, { expanded: !pr.expanded })}
                      >
                        {pr.expanded ? (
                          <>
                            <ChevronUp className="w-3.5 h-3.5" />
                            <span>收起</span>
                          </>
                        ) : (
                          <>
                            <ChevronDown className="w-3.5 h-3.5" />
                            <span>编辑</span>
                          </>
                        )}
                      </ComicButton>
                      <ComicButton
                        type="button"
                        size="sm"
                        variant="danger"
                        onClick={() => removePreset(pr.id)}
                      >
                        <Trash2 className="w-3.5 h-3.5" />
                      </ComicButton>
                    </div>
                  </div>

                  {!pr.expanded && pr.description && (
                    <div className="text-cocoa/80">{pr.description}</div>
                  )}

                  {/* Inline Live Test Panel */}
                  {isTestingThis && canLiveTest && (
                    <div className="rounded-xl border-2 border-cocoa/20 bg-paper p-3 space-y-2.5">
                      <div className="flex items-center justify-between gap-2">
                        <span className="font-bold text-cocoa">
                          实时测试预设 <code className="font-mono">{pr.name}</code>
                        </span>
                        <ComicButton
                          type="button"
                          size="sm"
                          variant="primary"
                          disabled={testPresetMutation.isPending}
                          onClick={() =>
                            testPresetMutation.mutate({ preset: pr.name, text: testSample })
                          }
                        >
                          <FlaskConical className="w-3.5 h-3.5" />
                          <span>
                            {testPresetMutation.isPending &&
                            testPresetMutation.variables?.preset === pr.name
                              ? '请求模型中…'
                              : '发送测试请求'}
                          </span>
                        </ComicButton>
                      </div>
                      <textarea
                        rows={2}
                        value={testSample}
                        onChange={(e) => setTestSample(e.target.value)}
                        placeholder="输入一段测试文章文本…"
                        className="comic-input w-full text-xs"
                      />
                      {testRes && (
                        <div
                          className={`rounded-xl border p-2.5 space-y-1 ${
                            testRes.ok
                              ? 'border-[#2C6B44]/40 bg-[#2C6B44]/5'
                              : 'border-adzuki/50 bg-adzuki-soft/30'
                          }`}
                        >
                          <div className="flex items-center gap-1.5 font-bold">
                            {testRes.ok ? (
                              <>
                                <CheckCircle2 className="w-4 h-4 text-[#2C6B44]" />
                                <span className="text-[#2C6B44]">
                                  调用成功 · {testRes.latency_ms ?? 0}ms
                                </span>
                                {testRes.bool_result !== undefined && (
                                  <StampBadge tone={testRes.bool_result ? 'matcha' : 'rain'}>
                                    解析结果：{testRes.bool_result ? 'true' : 'false'}
                                  </StampBadge>
                                )}
                              </>
                            ) : (
                              <>
                                <XCircle className="w-4 h-4 text-adzuki" />
                                <span className="text-adzuki">调用失败</span>
                              </>
                            )}
                          </div>
                          <div className="font-mono text-[11px] whitespace-pre-wrap break-all text-cocoa">
                            {testRes.ok ? testRes.output : testRes.error}
                          </div>
                        </div>
                      )}
                    </div>
                  )}

                  {/* Preset Edit Form */}
                  {pr.expanded && (
                    <div className="pt-3 border-t border-latte-light/70 space-y-3">
                      <div className="grid grid-cols-1 sm:grid-cols-2 lg:grid-cols-4 gap-3">
                        <label className="space-y-1">
                          <span className="font-bold text-latte block">预设名称（DSL 调用名）</span>
                          <input
                            value={pr.name}
                            onChange={(e) => updatePreset(pr.id, { name: e.target.value })}
                            placeholder="例如 default / brief / security"
                            className="comic-input w-full text-xs font-mono"
                          />
                        </label>

                        <label className="space-y-1">
                          <span className="font-bold text-latte block">所属服务节点</span>
                          <select
                            value={pr.provider}
                            onChange={(e) => updatePreset(pr.id, { provider: e.target.value })}
                            className="comic-input w-full text-xs font-mono"
                          >
                            <option value="">请选择节点…</option>
                            {providerNames.map((pn) => (
                              <option key={pn} value={pn}>
                                {pn}
                              </option>
                            ))}
                          </select>
                        </label>

                        <label className="space-y-1">
                          <span className="font-bold text-latte block">模型 ID</span>
                          <input
                            value={pr.model}
                            onChange={(e) => updatePreset(pr.id, { model: e.target.value })}
                            placeholder="如 gpt-4o-mini / deepseek-chat"
                            className="comic-input w-full text-xs font-mono"
                          />
                        </label>

                        <label className="space-y-1">
                          <span className="font-bold text-latte block">用途模式</span>
                          <select
                            value={pr.mode}
                            onChange={(e) =>
                              updatePreset(pr.id, { mode: e.target.value as LlmPresetMode })
                            }
                            className="comic-input w-full text-xs"
                          >
                            <option value="text">text · 文本摘要 (llm_abstract)</option>
                            <option value="bool">bool · 布尔过滤 (llm_match)</option>
                          </select>
                        </label>
                      </div>

                      <label className="space-y-1 block">
                        <span className="font-bold text-latte block">预设说明（展示给队员参考）</span>
                        <input
                          value={pr.description}
                          onChange={(e) => updatePreset(pr.id, { description: e.target.value })}
                          placeholder="一句话说明此预设的用途与风格"
                          className="comic-input w-full text-xs"
                        />
                      </label>

                      <div className="grid grid-cols-1 lg:grid-cols-2 gap-3">
                        <label className="space-y-1 block">
                          <span className="font-bold text-latte block">System Prompt</span>
                          <textarea
                            rows={3}
                            value={pr.system_prompt}
                            onChange={(e) =>
                              updatePreset(pr.id, { system_prompt: e.target.value })
                            }
                            placeholder="定义模型角色、输出格式与长度要求…"
                            className="comic-input w-full text-xs"
                          />
                        </label>
                        <label className="space-y-1 block">
                          <span className="font-bold text-latte block">
                            User Prompt 模板（可选，用 <code className="font-mono">{'{{input}}'}</code> 占位）
                          </span>
                          <textarea
                            rows={3}
                            value={pr.user_prompt_template}
                            onChange={(e) =>
                              updatePreset(pr.id, { user_prompt_template: e.target.value })
                            }
                            placeholder="留空则直接把文章内容作为用户消息发送"
                            className="comic-input w-full text-xs"
                          />
                        </label>
                      </div>

                      <div className="grid grid-cols-2 lg:grid-cols-4 gap-3">
                        <label className="space-y-1">
                          <span className="font-bold text-latte block">最大输出 Tokens</span>
                          <input
                            type="number"
                            min={1}
                            max={128000}
                            value={pr.max_tokens}
                            onChange={(e) =>
                              updatePreset(pr.id, { max_tokens: Number(e.target.value) })
                            }
                            className="comic-input w-full text-xs font-mono"
                          />
                        </label>

                        <label className="space-y-1">
                          <span className="font-bold text-latte block">Temperature（留空=默认）</span>
                          <input
                            type="number"
                            step="0.1"
                            min={0}
                            max={2}
                            value={pr.temperature}
                            onChange={(e) => updatePreset(pr.id, { temperature: e.target.value })}
                            placeholder="默认"
                            className="comic-input w-full text-xs font-mono"
                          />
                        </label>

                        <label className="space-y-1">
                          <span className="font-bold text-latte block">最大输入字符数</span>
                          <input
                            type="number"
                            min={64}
                            max={500000}
                            value={pr.max_input_chars}
                            onChange={(e) =>
                              updatePreset(pr.id, { max_input_chars: Number(e.target.value) })
                            }
                            className="comic-input w-full text-xs font-mono"
                          />
                        </label>

                        <label className="space-y-1">
                          <span className="font-bold text-latte block">推理强度</span>
                          <select
                            value={pr.reasoning_effort}
                            onChange={(e) =>
                              updatePreset(pr.id, { reasoning_effort: e.target.value })
                            }
                            className="comic-input w-full text-xs font-mono"
                          >
                            {REASONING_OPTIONS.map((opt) => (
                              <option key={opt.value} value={opt.value}>
                                {opt.label}
                              </option>
                            ))}
                          </select>
                        </label>
                      </div>
                    </div>
                  )}
                </div>
              );
            })}
          </div>
        )}
      </div>
    </section>
  );
};
