import React, { useEffect, useMemo, useRef, useState } from 'react';
import { useSearchParams } from 'react-router-dom';
import { useMutation, useQuery, useQueryClient } from '@tanstack/react-query';
import {
  AlertTriangle,
  BookOpen,
  CheckCircle2,
  Code2,
  Copy,
  Filter,
  FlaskConical,
  Play,
  Save,
  Search,
  SlidersHorizontal,
  Sparkles,
  Tags,
  XCircle,
} from 'lucide-react';
import { api, ApiError } from '@/api/client';
import type { DslPreviewItem, DslValidationIssue } from '@/api/types';
import { DslEditor, type DslEditorHandle } from '@/components/DslEditor';
import {
  NamespaceMapEditor,
  nsMapToRows,
  nsRowsToMap,
  type NamespaceRow,
} from '@/components/NamespaceMapEditor';
import { ComicButton, PawPrintIcon, PawSwitch, StampBadge } from '@/components/ui';
import {
  buildFunctionDocs,
  CUSTOM_NS_GUIDE_SNIPPETS,
  DEFAULT_DESCRIPTION_MAX_CHARS,
  DSL_ARTICLE_VARS,
  DSL_CONSTANTS,
  DSL_FEED_VARS,
  DSL_OPERATOR_GROUPS,
  DSL_RECIPES,
  DSL_SHORTCUT_VARS,
  FUNCTION_CATEGORY_LABELS,
  type DslFunctionCategory,
  type DslRecipe,
} from '@/lib/dslDocs';
import { CTF_FILTER_PRESETS } from '@/lib/filterPresets';
import { useMascot } from '@/mascot/MascotContext';

interface SamplePost {
  title: string;
  tagsText: string;
  summary: string;
  customAttrsText: string;
}

type DocTab = 'examples' | 'vars' | 'syntax' | 'functions' | 'llm' | 'custom_ns';

const SAMPLE_CTF_POST: SamplePost = {
  title: '强网杯 Web 反序列化 Writeup',
  tagsText: 'CTF, Web, Writeup',
  summary: '复现了本次比赛的一道 PHP 反序列化与绕过链题目，整理了完整的利用思路和 exp。',
  customAttrsText: '',
};

const SAMPLE_LIFE_POST: SamplePost = {
  title: '周末和朋友吃火锅的日常碎碎念',
  tagsText: '生活, 日常',
  summary: '难得周末休息一天，打卡了学校旁边新开的火锅店，顺便拍了几张猫猫照片。',
  customAttrsText: '',
};

const SAMPLE_SKIP_PUSH_POST: SamplePost = {
  title: '个人随手记（已标 skip-push）',
  tagsText: '随笔',
  summary: '这是一篇在 RSS/Atom 中带有 rsscat:skip-push="true" 自定义属性的文章，不应该推送到战队群。',
  customAttrsText: 'rsscat:skip-push=true',
};

function parseSampleAttrsText(raw: string): Record<string, string> {
  const out: Record<string, string> = {};
  for (const part of raw.split(/[\n,，]+/)) {
    const trimmed = part.trim();
    if (!trimmed) continue;
    const eqIdx = trimmed.indexOf('=');
    if (eqIdx === -1) {
      out[trimmed] = 'true';
    } else {
      const k = trimmed.slice(0, eqIdx).trim();
      const v = trimmed.slice(eqIdx + 1).trim();
      if (k) out[k] = v;
    }
  }
  return out;
}

const ACTIVE_FIELD_LABELS: Record<'filter_expr' | 'title_expr' | 'description_expr', string> = {
  filter_expr: '筛选条件',
  title_expr: '自定义推送标题',
  description_expr: '自定义推送简介',
};

const DOC_TABS: Array<{ id: DocTab; label: string }> = [
  { id: 'examples', label: '速查示例' },
  { id: 'vars', label: '变量与常量' },
  { id: 'syntax', label: '运算符与语法' },
  { id: 'functions', label: '内置函数' },
  { id: 'llm', label: 'LLM 摘要与过滤' },
  { id: 'custom_ns', label: '自定义 NS 与属性' },
];

export const DslStudioPage: React.FC = () => {
  const [searchParams, setSearchParams] = useSearchParams();
  const queryClient = useQueryClient();
  const { say } = useMascot();

  const initialFeedId = searchParams.get('feedId') ? Number(searchParams.get('feedId')) : null;
  const [selectedFeedId, setSelectedFeedId] = useState<number | null>(initialFeedId);
  const [filterExpr, setFilterExpr] = useState('');
  const [titleExpr, setTitleExpr] = useState('');
  const [descExpr, setDescExpr] = useState('');
  const [showStyleSection, setShowStyleSection] = useState(false);
  const [showNsSection, setShowNsSection] = useState(false);
  const [nsRows, setNsRows] = useState<NamespaceRow[]>([]);
  const [copiedSnippetId, setCopiedSnippetId] = useState<string | null>(null);
  const [activeField, setActiveField] = useState<'filter_expr' | 'title_expr' | 'description_expr'>(
    'filter_expr',
  );

  // Preview panel state
  const [previewSource, setPreviewSource] = useState<'sample' | 'feed' | 'url'>(
    initialFeedId ? 'feed' : 'sample',
  );
  const [customFeedUrl, setCustomFeedUrl] = useState('');
  const [samplePost, setSamplePost] = useState<SamplePost>(SAMPLE_CTF_POST);
  const [fastPreview, setFastPreview] = useState(true);
  const [maxItems, setMaxItems] = useState(5);
  const [previewResults, setPreviewResults] = useState<DslPreviewItem[]>([]);
  const [previewError, setPreviewError] = useState('');

  // Documentation panel state (open by default so users can discover functions/constants/LLM)
  const [showRefDrawer, setShowRefDrawer] = useState(true);
  const [docTab, setDocTab] = useState<DocTab>('functions');
  const [fnCategory, setFnCategory] = useState<DslFunctionCategory | 'all'>('all');
  const [fnSearch, setFnSearch] = useState('');

  // Live validation state
  const [validationIssues, setValidationIssues] = useState<DslValidationIssue[]>([]);
  const [validationValid, setValidationValid] = useState(true);

  const filterRef = useRef<DslEditorHandle | null>(null);
  const titleRef = useRef<DslEditorHandle | null>(null);
  const descRef = useRef<DslEditorHandle | null>(null);
  const docsRef = useRef<HTMLElement | null>(null);
  const loadedFeedIdRef = useRef<number | null>(null);

  const feedsQuery = useQuery({
    queryKey: ['feeds'],
    queryFn: () => api.listFeeds(),
  });
  const refQuery = useQuery({
    queryKey: ['dsl-reference'],
    queryFn: () => api.getDslReference(),
    staleTime: 300_000,
  });

  const feeds = feedsQuery.data?.feeds ?? [];
  const dslRef = refQuery.data;
  const llmMeta = dslRef?.llm;
  const llmPresets = llmMeta?.presets ?? [];
  const textPresets = llmPresets.filter((p) => p.mode !== 'bool');
  const boolPresets = llmPresets.filter((p) => p.mode === 'bool');
  const hasDefaultAbstractPreset = Boolean(
    llmMeta?.default_abstract_preset &&
      textPresets.some((p) => p.name === llmMeta.default_abstract_preset),
  );
  const hasAnyTextPreset = textPresets.length > 0;
  const usesSummaryFn =
    filterExpr.includes('llm_') || titleExpr.includes('llm_') || descExpr.includes('llm_');

  const functionDocs = useMemo(() => buildFunctionDocs(dslRef?.functions), [dslRef?.functions]);

  const filteredFunctions = useMemo(() => {
    const q = fnSearch.trim().toLowerCase();
    return functionDocs.filter((fn) => {
      if (fnCategory !== 'all' && fn.category !== fnCategory) return false;
      if (!q) return true;
      return (
        fn.name.toLowerCase().includes(q) ||
        fn.signature.toLowerCase().includes(q) ||
        fn.desc.toLowerCase().includes(q) ||
        fn.example.toLowerCase().includes(q)
      );
    });
  }, [functionDocs, fnCategory, fnSearch]);

  // Load feed expressions only when switching to a newly selected feed
  useEffect(() => {
    if (!selectedFeedId) {
      loadedFeedIdRef.current = null;
      return;
    }
    if (loadedFeedIdRef.current === selectedFeedId) return;
    const found = feeds.find((f) => f.id === selectedFeedId);
    if (found) {
      loadedFeedIdRef.current = selectedFeedId;
      setFilterExpr(found.filter_expr);
      setTitleExpr(found.title_expr);
      setDescExpr(found.description_expr);
      const nsEntries = nsMapToRows(found.custom_namespaces);
      setNsRows(nsEntries);
      setShowNsSection(nsEntries.length > 0);
      setShowStyleSection(Boolean(found.title_expr.trim() || found.description_expr.trim()));
      setPreviewSource('feed');
      say('think', `已打开「${found.name}」的过滤规则，可以先在右边拿最近文章试跑看看~`);
    }
  }, [selectedFeedId, feeds, say]);

  // Debounced live validation
  useEffect(() => {
    const timer = window.setTimeout(async () => {
      if (!filterExpr.trim() && !titleExpr.trim() && !descExpr.trim()) {
        setValidationIssues([]);
        setValidationValid(true);
        return;
      }
      try {
        const res = await api.validateDsl({
          filter_expr: filterExpr,
          title_expr: titleExpr,
          description_expr: descExpr,
        });
        setValidationValid(res.valid);
        setValidationIssues(res.issues);
        const firstErr = res.issues.find((i) => i.severity === 'error');
        if (firstErr) {
          say('angry', `人，第 ${firstErr.line} 行这句规则写得有点小问题，猫帮你标出来了！`);
        }
      } catch {
        // Ignore transient network errors while typing
      }
    }, 350);

    return () => window.clearTimeout(timer);
  }, [filterExpr, titleExpr, descExpr, say]);

  const issuesByField = useMemo(() => {
    const map: Record<string, DslValidationIssue[]> = {
      filter_expr: [],
      title_expr: [],
      description_expr: [],
    };
    for (const iss of validationIssues) {
      (map[iss.field] ??= []).push(iss);
    }
    return map;
  }, [validationIssues]);

  const previewMutation = useMutation({
    mutationFn: async () => {
      const nsMap = nsRowsToMap(nsRows);
      const payload: Parameters<typeof api.previewDsl>[0] = {
        filter_expr: filterExpr,
        title_expr: titleExpr,
        description_expr: descExpr,
        dry_run_llm: fastPreview,
        max_items: maxItems,
      };
      if (selectedFeedId || Object.keys(nsMap).length > 0) {
        payload.custom_namespaces = nsMap;
      }
      if (previewSource === 'feed' && selectedFeedId) {
        payload.feed_id = selectedFeedId;
      } else if (previewSource === 'url' && customFeedUrl.trim()) {
        payload.feed_url = customFeedUrl.trim();
      } else {
        const tags = samplePost.tagsText
          .split(/[,，\s]+/)
          .map((t) => t.trim())
          .filter(Boolean);
        const attrs = parseSampleAttrsText(samplePost.customAttrsText);
        payload.article = {
          title: samplePost.title,
          link: 'https://blog.example.com/posts/sample',
          summary: samplePost.summary,
          plain_content: samplePost.summary,
          author: 'Team Member',
          tags,
          ...(Object.keys(attrs).length > 0 ? { attrs } : {}),
          feed: {
            title: feeds.find((f) => f.id === selectedFeedId)?.name || '我的博客',
            url: 'https://blog.example.com/atom.xml',
          },
        };
      }
      return api.previewDsl(payload);
    },
    onMutate: () => {
      setPreviewError('');
      say('think', '猫正在对照你的规则试跑一遍，看看哪些文章会发到群里…');
    },
    onSuccess: (res) => {
      setPreviewResults(res.results);
      setValidationIssues(res.validation.issues);
      setValidationValid(res.validation.valid);
      const matched = res.results.filter((r) => r.ok && r.matched).length;
      const skipped = res.results.filter((r) => r.ok && !r.matched).length;
      say(
        'happy',
        `预览好了！${res.results.length} 篇里有 ${matched} 篇会推到群里，${skipped} 篇会被过滤跳过~`,
        5000,
      );
    },
    onError: (err) => {
      const msg = err instanceof ApiError ? err.message : '预览失败，请稍后重试';
      setPreviewError(msg);
      say('wet', `预览没跑通：${msg}`, 6000);
    },
  });

  const saveToFeedMutation = useMutation({
    mutationFn: async () => {
      if (!selectedFeedId) throw new Error('请先选择一个博客');
      return api.updateFeed(selectedFeedId, {
        filter_expr: filterExpr,
        title_expr: titleExpr,
        description_expr: descExpr,
        custom_namespaces: nsRowsToMap(nsRows),
      });
    },
    onSuccess: (res) => {
      queryClient.invalidateQueries({ queryKey: ['feeds'] });
      say('happy', `「${res.feed.name}」的过滤规则保存好啦！之后发新文按这条来~`, 5000);
    },
    onError: (err) => {
      say('angry', err instanceof ApiError ? err.message : '保存失败', 6000);
    },
  });

  const openDocTab = (tab: DocTab) => {
    setShowRefDrawer(true);
    setDocTab(tab);
    window.setTimeout(() => {
      docsRef.current?.scrollIntoView?.({ behavior: 'smooth', block: 'start' });
    }, 50);
  };

  const insertIntoField = (
    field: 'filter_expr' | 'title_expr' | 'description_expr',
    snippet: string,
  ) => {
    if (field !== 'filter_expr') {
      setShowStyleSection(true);
    }
    setActiveField(field);
    const target =
      field === 'filter_expr'
        ? filterRef.current
        : field === 'title_expr'
          ? titleRef.current
          : descRef.current;
    if (target) {
      target.insertAtCursor(snippet);
      return;
    }
    if (field === 'filter_expr') {
      setFilterExpr((prev) => (prev ? `${prev} ${snippet}` : snippet));
    } else if (field === 'title_expr') {
      setTitleExpr((prev) => (prev ? `${prev} ${snippet}` : snippet));
    } else {
      setDescExpr((prev) => (prev ? `${prev} ${snippet}` : snippet));
    }
  };

  const insertIntoActive = (snippet: string) => {
    insertIntoField(activeField, snippet);
  };

  const applyFilterPreset = (preset: (typeof CTF_FILTER_PRESETS)[number]) => {
    setFilterExpr(preset.filter_expr);
    say('happy', `已填入「${preset.label}」，点右边「预览效果」验证一下吧~`, 4000);
  };

  const applyRecipe = (recipe: DslRecipe) => {
    setFilterExpr(recipe.filter_expr);
    setTitleExpr(recipe.title_expr);
    setDescExpr(recipe.description_expr);
    if (recipe.title_expr.trim() || recipe.description_expr.trim()) {
      setShowStyleSection(true);
    }
    say('happy', `已填入示例「${recipe.title}」，可以点右边「预览效果」试试看~`, 4500);
  };

  const applyLlmSummaryShortcut = () => {
    if (!hasAnyTextPreset) {
      openDocTab('llm');
      return;
    }
    setShowStyleSection(true);
    setActiveField('description_expr');
    if (hasDefaultAbstractPreset) {
      setDescExpr('llm_abstract(try_fetch_article() ?? plain_content)');
    } else {
      const firstPreset = textPresets[0];
      setDescExpr(
        `llm_abstract_with("${firstPreset.name}", title, try_fetch_article() ?? plain_content)`,
      );
    }
  };

  const detectedNamespaces = useMemo(() => {
    const out: Record<string, string> = {};
    for (const item of previewResults) {
      if (!item.detected_namespaces) continue;
      for (const [k, v] of Object.entries(item.detected_namespaces)) {
        out[k] = v;
      }
    }
    return out;
  }, [previewResults]);

  const applySkipPushChip = () => {
    const trimmed = filterExpr.trim();
    if (!trimmed) {
      setFilterExpr('not attr_bool("skip-push")');
    } else if (!trimmed.includes('skip-push')) {
      setFilterExpr(`not attr_bool("skip-push") and (${trimmed})`);
    }
  };

  const handleCopySnippet = async (id: string, text: string) => {
    try {
      await navigator.clipboard?.writeText(text);
      setCopiedSnippetId(id);
      window.setTimeout(() => setCopiedSnippetId((curr) => (curr === id ? null : curr)), 2000);
    } catch {
      // Clipboard may be unavailable in test or non-HTTPS environments
    }
  };

  const renderIssuePills = (field: 'filter_expr' | 'title_expr' | 'description_expr') => {
    const list = issuesByField[field] ?? [];
    if (list.length === 0) return null;
    return (
      <div className="space-y-1 mt-2">
        {list.map((iss, i) => (
          <div
            key={i}
            className={`text-xs rounded-xl px-3 py-1.5 border flex items-start gap-1.5 ${
              iss.severity === 'error'
                ? 'bg-adzuki-soft border-adzuki text-[#8F2F36]'
                : 'bg-butter-soft border-[#DDA83B] text-[#7A540E]'
            }`}
          >
            {iss.severity === 'error' ? (
              <XCircle className="w-3.5 h-3.5 shrink-0 mt-0.5" />
            ) : (
              <AlertTriangle className="w-3.5 h-3.5 shrink-0 mt-0.5" />
            )}
            <span>
              第 {iss.line} 行第 {iss.column} 列：{iss.message}
            </span>
          </div>
        ))}
      </div>
    );
  };

  return (
    <div className="space-y-5">
      {/* Top toolbar */}
      <section className="comic-card bg-paper p-5 flex flex-col lg:flex-row lg:items-center justify-between gap-4">
        <div>
          <h1 className="font-display font-bold text-2xl text-cocoa flex items-center gap-2">
            <Filter className="w-6 h-6 text-[#C48512]" />
            <span>过滤规则</span>
          </h1>
          <p className="text-xs sm:text-sm text-latte mt-0.5">
            不想把生活随笔发到战队群？在这里设置筛选条件、自定义标题/简介或 LLM 摘要，并用最近文章实时预览效果。
          </p>
        </div>

        <div className="flex flex-wrap lg:flex-nowrap items-center gap-2 shrink-0">
          <select
            className="comic-input text-sm w-52"
            value={selectedFeedId ?? ''}
            onChange={(e) => {
              const id = e.target.value ? Number(e.target.value) : null;
              setSelectedFeedId(id);
              if (id) {
                setSearchParams({ feedId: String(id) });
              } else {
                setSearchParams({});
              }
            }}
            aria-label="选择要设置规则的博客"
          >
            <option value="">自由测试（不绑定博客）</option>
            {feeds.map((f) => (
              <option key={f.id} value={f.id}>
                博客：{f.name}
              </option>
            ))}
          </select>

          <ComicButton
            variant="secondary"
            onClick={() => {
              if (showRefDrawer) {
                setShowRefDrawer(false);
              } else {
                openDocTab(docTab);
              }
            }}
          >
            <BookOpen className="w-4 h-4" />
            <span>{showRefDrawer ? '收起文档' : '表达式文档'}</span>
          </ComicButton>

          {selectedFeedId && (
            <ComicButton
              variant="primary"
              disabled={!validationValid || saveToFeedMutation.isPending}
              onClick={() => saveToFeedMutation.mutate()}
            >
              <Save className="w-4 h-4" />
              <span>{saveToFeedMutation.isPending ? '保存中…' : '保存规则'}</span>
            </ComicButton>
          )}
        </div>
      </section>

      {/* Quick CTF & Life-filter presets */}
      <div className="flex flex-wrap items-center gap-2">
        <span className="text-xs font-bold text-latte">常用模板：</span>
        {CTF_FILTER_PRESETS.map((preset) => (
          <button
            key={preset.id}
            type="button"
            onClick={() => applyFilterPreset(preset)}
            className="px-3 py-1 rounded-full border-2 border-cocoa bg-butter-soft/75 hover:bg-butter text-xs font-semibold text-cocoa transition-colors cursor-pointer"
            title={preset.shortDesc}
          >
            {preset.label}
          </button>
        ))}
        <button
          type="button"
          onClick={() => openDocTab('llm')}
          className="px-3 py-1 rounded-full border-2 border-cocoa bg-matcha-soft/75 hover:bg-matcha-soft text-xs font-semibold text-cocoa transition-colors cursor-pointer inline-flex items-center gap-1"
        >
          <Sparkles className="w-3.5 h-3.5 text-[#2C6B44]" />
          <span>LLM 摘要与智能过滤</span>
        </button>
      </div>

      {/* Main 2-column workspace: rules (left) + live preview (right) */}
      <div className="grid grid-cols-1 lg:grid-cols-12 gap-5 items-start">
        {/* Left column: Filter rule + optional display styling */}
        <div className="lg:col-span-7 space-y-4">
          {/* Primary Card: Filter rule */}
          <div
            onClick={() => setActiveField('filter_expr')}
            className={`comic-card p-5 bg-paper transition-colors ${
              activeField === 'filter_expr' ? 'ring-2 ring-adzuki/60' : ''
            }`}
          >
            <div className="flex flex-wrap items-center justify-between gap-2 mb-2">
              <div className="flex items-center gap-2">
                <StampBadge tone="adzuki">筛选条件</StampBadge>
                <span className="font-display font-bold text-base">哪些文章要推送到群里？</span>
              </div>
              <div className="flex flex-wrap gap-1.5">
                <button
                  type="button"
                  onClick={() => setFilterExpr('not has_tag("生活") and not has_tag("日常")')}
                  className="text-[11px] px-2.5 py-0.5 rounded-full bg-warm hover:bg-adzuki-soft border border-latte-light cursor-pointer"
                >
                  + 排除生活标签
                </button>
                <button
                  type="button"
                  onClick={() => setFilterExpr('not icontains(title, "日常")')}
                  className="text-[11px] px-2.5 py-0.5 rounded-full bg-warm hover:bg-adzuki-soft border border-latte-light cursor-pointer"
                >
                  + 排除标题含「日常」
                </button>
                <button
                  type="button"
                  onClick={() =>
                    setFilterExpr('has_tag("CTF") or icontains(title, "writeup")')
                  }
                  className="text-[11px] px-2.5 py-0.5 rounded-full bg-warm hover:bg-adzuki-soft border border-latte-light cursor-pointer"
                >
                  + 只推 CTF / Writeup
                </button>
                <button
                  type="button"
                  onClick={applySkipPushChip}
                  className="text-[11px] px-2.5 py-0.5 rounded-full bg-matcha-soft/80 hover:bg-matcha-soft border border-cocoa/50 cursor-pointer"
                >
                  + 跳过 skip-push 文章
                </button>
              </div>
            </div>
            <p className="text-xs text-latte mb-2.5 leading-relaxed">
              留空表示所有新文章都会发到群里；填好条件后，只有表达式返回真（true）的文章才会推送，生活日常等会被安静跳过。支持代码自动补全与下方完整表达式文档。
            </p>
            <DslEditor
              value={filterExpr}
              onChange={setFilterExpr}
              reference={dslRef}
              issues={issuesByField.filter_expr}
              editorRef={filterRef}
              placeholder='留空默认全部推送，例如：not has_tag("生活") and not icontains(title, "日常")'
            />
            {renderIssuePills('filter_expr')}
          </div>

          {/* Secondary Collapsible Section: Optional group message styling */}
          <div className="comic-card bg-paper p-4 space-y-3">
            <button
              type="button"
              onClick={() => setShowStyleSection((v) => !v)}
              className="w-full flex items-center justify-between text-left cursor-pointer"
            >
              <div className="flex items-center gap-2">
                <SlidersHorizontal className="w-4 h-4 text-latte" />
                <span className="font-display font-bold text-sm text-cocoa">
                  进阶：自定义群消息标题、简介与 LLM 摘要（选填）
                </span>
                {(titleExpr.trim() || descExpr.trim()) && (
                  <StampBadge tone="butter">已自定义</StampBadge>
                )}
              </div>
              <span className="text-xs text-latte">{showStyleSection ? '收起' : '展开'}</span>
            </button>

            {showStyleSection && (
              <div className="space-y-4 pt-3 border-t-2 border-dashed border-warm">
                {/* Title customization */}
                <div
                  onClick={() => setActiveField('title_expr')}
                  className={`rounded-2xl p-3.5 border border-latte-light/80 bg-cream/50 ${
                    activeField === 'title_expr' ? 'ring-2 ring-adzuki/50' : ''
                  }`}
                >
                  <div className="flex flex-wrap items-center justify-between gap-2 mb-1.5">
                    <span className="text-xs font-bold text-cocoa">自定义推送标题</span>
                    <button
                      type="button"
                      onClick={() => setTitleExpr('`[${feed.title}] ${trim(title)}`')}
                      className="text-[11px] px-2 py-0.5 rounded-full bg-paper hover:bg-butter-soft border border-latte-light cursor-pointer"
                    >
                      + 加上博客名前缀
                    </button>
                  </div>
                  <p className="text-[11px] text-latte mb-2">留空则直接使用文章原标题。</p>
                  <DslEditor
                    value={titleExpr}
                    onChange={setTitleExpr}
                    reference={dslRef}
                    issues={issuesByField.title_expr}
                    editorRef={titleRef}
                    placeholder='留空使用原标题，例如：`[${feed.title}] ${title}`'
                  />
                  {renderIssuePills('title_expr')}
                </div>

                {/* Description customization */}
                <div
                  onClick={() => setActiveField('description_expr')}
                  className={`rounded-2xl p-3.5 border border-latte-light/80 bg-cream/50 ${
                    activeField === 'description_expr' ? 'ring-2 ring-adzuki/50' : ''
                  }`}
                >
                  <div className="flex flex-wrap items-center justify-between gap-2 mb-1.5">
                    <span className="text-xs font-bold text-cocoa">自定义推送简介 / LLM 摘要</span>
                    <div className="flex flex-wrap gap-1">
                      <button
                        type="button"
                        onClick={() =>
                          setDescExpr(`truncate(plain_content, ${DEFAULT_DESCRIPTION_MAX_CHARS})`)
                        }
                        className="text-[11px] px-2 py-0.5 rounded-full bg-paper hover:bg-matcha-soft border border-latte-light cursor-pointer"
                      >
                        + 截取前 {DEFAULT_DESCRIPTION_MAX_CHARS} 字
                      </button>
                      <button
                        type="button"
                        onClick={applyLlmSummaryShortcut}
                        className="text-[11px] px-2 py-0.5 rounded-full bg-paper hover:bg-butter-soft border border-latte-light cursor-pointer inline-flex items-center gap-1"
                      >
                        <Sparkles className="w-3 h-3 text-[#C48512]" />
                        <span>
                          {hasAnyTextPreset ? '+ LLM 自动生成摘要' : 'LLM 摘要用法（未开启）'}
                        </span>
                      </button>
                    </div>
                  </div>
                  <p className="text-[11px] text-latte mb-2 leading-relaxed">
                    留空则使用文章自带简介（超过 {DEFAULT_DESCRIPTION_MAX_CHARS} 字会自动按字符截断）。也可使用{' '}
                    <code className="font-mono text-cocoa">truncate(plain_content, 500)</code> 自定义字数，或调用{' '}
                    <code className="font-mono text-cocoa">llm_abstract(...)</code> 由 LLM 总结文章内容。
                  </p>
                  <DslEditor
                    value={descExpr}
                    onChange={setDescExpr}
                    reference={dslRef}
                    issues={issuesByField.description_expr}
                    editorRef={descRef}
                    placeholder={`留空默认取文章简介（最多 ${DEFAULT_DESCRIPTION_MAX_CHARS} 字），例如：truncate(plain_content, ${DEFAULT_DESCRIPTION_MAX_CHARS})`}
                  />
                  {renderIssuePills('description_expr')}
                </div>
              </div>
            )}
          </div>

          {/* Collapsible Optional Custom XML Namespace Mapping */}
          <div className="comic-card bg-paper p-4 space-y-3">
            <button
              type="button"
              onClick={() => setShowNsSection((v) => !v)}
              className="w-full flex items-center justify-between text-left cursor-pointer"
            >
              <div className="flex items-center gap-2">
                <Tags className="w-4 h-4 text-latte" />
                <span className="font-display font-bold text-sm text-cocoa">
                  自定义 XML 命名空间映射（xmlns，选填）
                </span>
                {Object.keys(nsRowsToMap(nsRows)).length > 0 && (
                  <StampBadge tone="matcha">
                    已配置 {Object.keys(nsRowsToMap(nsRows)).length} 个
                  </StampBadge>
                )}
              </div>
              <span className="text-xs text-latte">{showNsSection ? '收起' : '展开'}</span>
            </button>

            {showNsSection && (
              <div className="pt-3 border-t-2 border-dashed border-warm">
                <NamespaceMapEditor rows={nsRows} onChange={setNsRows} />
              </div>
            )}
          </div>
        </div>

        {/* Right column: Live preview */}
        <div className="lg:col-span-5 space-y-4">
          <div className="comic-card bg-paper p-5 space-y-4">
            <div className="flex items-center justify-between gap-2">
              <h2 className="font-display font-bold text-lg flex items-center gap-2">
                <FlaskConical className="w-5 h-5 text-adzuki" />
                <span>效果预览</span>
              </h2>
              <StampBadge tone={validationValid ? 'matcha' : 'rain'}>
                {validationValid ? (
                  <>
                    <CheckCircle2 className="w-3.5 h-3.5" />
                    <span>规则可用</span>
                  </>
                ) : (
                  <>
                    <XCircle className="w-3.5 h-3.5" />
                    <span>规则有误</span>
                  </>
                )}
              </StampBadge>
            </div>

            {/* Source selector */}
            <div className="flex flex-wrap gap-1.5">
              {selectedFeedId && (
                <button
                  type="button"
                  onClick={() => setPreviewSource('feed')}
                  className={`px-3 py-1 rounded-full text-xs border-2 cursor-pointer ${
                    previewSource === 'feed'
                      ? 'bg-adzuki-soft border-cocoa font-bold text-cocoa'
                      : 'bg-warm border-transparent text-latte hover:text-cocoa'
                  }`}
                >
                  用当前博客最新文章
                </button>
              )}
              <button
                type="button"
                onClick={() => setPreviewSource('sample')}
                className={`px-3 py-1 rounded-full text-xs border-2 cursor-pointer ${
                  previewSource === 'sample'
                    ? 'bg-adzuki-soft border-cocoa font-bold text-cocoa'
                    : 'bg-warm border-transparent text-latte hover:text-cocoa'
                }`}
              >
                用示例文章试跑
              </button>
              <button
                type="button"
                onClick={() => setPreviewSource('url')}
                className={`px-3 py-1 rounded-full text-xs border-2 cursor-pointer ${
                  previewSource === 'url'
                    ? 'bg-adzuki-soft border-cocoa font-bold text-cocoa'
                    : 'bg-warm border-transparent text-latte hover:text-cocoa'
                }`}
              >
                用任意 RSS 地址
              </button>
            </div>

            {previewSource === 'url' && (
              <input
                type="url"
                value={customFeedUrl}
                onChange={(e) => setCustomFeedUrl(e.target.value)}
                placeholder="https://yourname.github.io/atom.xml"
                className="comic-input w-full text-xs font-mono"
              />
            )}

            {previewSource === 'sample' && (
              <div className="space-y-2.5 rounded-2xl bg-warm/60 border border-latte-light/80 p-3.5">
                <div className="flex flex-wrap items-center gap-1.5">
                  <span className="text-[11px] font-bold text-latte">快速填入：</span>
                  <button
                    type="button"
                    onClick={() => setSamplePost(SAMPLE_CTF_POST)}
                    className="px-2.5 py-0.5 rounded-full text-[11px] border border-cocoa bg-matcha-soft/80 hover:bg-matcha-soft text-cocoa font-semibold cursor-pointer"
                  >
                    CTF Writeup 示例
                  </button>
                  <button
                    type="button"
                    onClick={() => setSamplePost(SAMPLE_LIFE_POST)}
                    className="px-2.5 py-0.5 rounded-full text-[11px] border border-cocoa bg-butter-soft/80 hover:bg-butter text-cocoa font-semibold cursor-pointer"
                  >
                    生活日常示例
                  </button>
                  <button
                    type="button"
                    onClick={() => setSamplePost(SAMPLE_SKIP_PUSH_POST)}
                    className="px-2.5 py-0.5 rounded-full text-[11px] border border-cocoa bg-adzuki-soft/80 hover:bg-adzuki-soft text-cocoa font-semibold cursor-pointer"
                  >
                    带 skip-push 示例
                  </button>
                </div>

                <div>
                  <label className="block text-[11px] font-bold text-latte mb-1">文章标题</label>
                  <input
                    className="comic-input w-full text-xs"
                    value={samplePost.title}
                    onChange={(e) => setSamplePost({ ...samplePost, title: e.target.value })}
                  />
                </div>
                <div>
                  <label className="block text-[11px] font-bold text-latte mb-1">
                    文章标签（用逗号分隔）
                  </label>
                  <input
                    className="comic-input w-full text-xs"
                    value={samplePost.tagsText}
                    onChange={(e) => setSamplePost({ ...samplePost, tagsText: e.target.value })}
                    placeholder="例如：生活, 日常 或 CTF, Web"
                  />
                </div>
                <div>
                  <label className="block text-[11px] font-bold text-latte mb-1">文章简介</label>
                  <textarea
                    rows={2}
                    className="comic-input w-full text-xs"
                    value={samplePost.summary}
                    onChange={(e) => setSamplePost({ ...samplePost, summary: e.target.value })}
                  />
                </div>
                <div>
                  <label className="block text-[11px] font-bold text-latte mb-1">
                    自定义 XML 属性（选填，key=value）
                  </label>
                  <input
                    className="comic-input w-full text-xs font-mono"
                    value={samplePost.customAttrsText}
                    onChange={(e) =>
                      setSamplePost({ ...samplePost, customAttrsText: e.target.value })
                    }
                    placeholder="例如：rsscat:skip-push=true, rsscat:topic=web"
                  />
                </div>
              </div>
            )}

            <div className="flex flex-wrap items-center justify-between gap-3">
              {previewSource !== 'sample' ? (
                <div className="flex items-center gap-2 text-xs text-latte">
                  <span>测试最近</span>
                  <input
                    type="number"
                    min={1}
                    max={10}
                    value={maxItems}
                    onChange={(e) => setMaxItems(Math.max(1, Math.min(10, Number(e.target.value) || 5)))}
                    className="comic-input w-14 py-1 px-2 text-center text-xs font-mono"
                  />
                  <span>篇文章</span>
                </div>
              ) : (
                <span className="text-xs text-latte">改完标题或标签就能马上测试</span>
              )}

              <ComicButton
                variant="primary"
                size="sm"
                disabled={!validationValid || previewMutation.isPending}
                onClick={() => previewMutation.mutate()}
              >
                <Play className="w-3.5 h-3.5" />
                <span>{previewMutation.isPending ? '测试中…' : '预览效果'}</span>
              </ComicButton>
            </div>

            {usesSummaryFn && (
              <div className="pt-1">
                <PawSwitch
                  checked={fastPreview}
                  onCheckedChange={setFastPreview}
                  label="快速预览模式（跳过真实 LLM 调用）"
                  description="开启后只检查条件与格式并返回占位结果，关闭后会真实调用 LLM 生成摘要"
                />
              </div>
            )}

            {previewError && (
              <div className="p-3 rounded-xl bg-adzuki-soft border-2 border-adzuki text-xs text-[#8F2F36]">
                {previewError}
              </div>
            )}

            {/* Preview result cards */}
            {previewResults.length > 0 && (
              <div className="space-y-3 pt-2 border-t-2 border-dashed border-warm">
                {Object.keys(detectedNamespaces).length > 0 && (
                  <div className="flex flex-wrap items-center gap-1.5 rounded-xl bg-matcha-soft/50 border border-cocoa/30 px-3 py-2 text-[11px] text-cocoa">
                    <span className="font-bold">已识别 XML 命名空间：</span>
                    {Object.entries(detectedNamespaces).map(([pfx, uri]) => (
                      <code
                        key={pfx}
                        className="font-mono bg-paper px-1.5 py-0.5 rounded border border-latte-light break-all"
                      >
                        xmlns:{pfx}="{uri}"
                      </code>
                    ))}
                  </div>
                )}

                {previewResults.map((item, idx) => (
                  <div
                    key={idx}
                    className="rounded-2xl border-2 border-cocoa bg-cream/70 p-3.5 space-y-2"
                  >
                    <div className="flex items-start justify-between gap-2">
                      <div className="font-semibold text-xs text-cocoa truncate" title={item.article_title}>
                        {item.article_title || '(无标题)'}
                      </div>
                      {!item.ok ? (
                        <StampBadge tone="rain">规则报错</StampBadge>
                      ) : item.matched ? (
                        <StampBadge tone="matcha">会推到群里</StampBadge>
                      ) : (
                        <StampBadge tone="warm">已过滤，不推群</StampBadge>
                      )}
                    </div>

                    {item.custom_attributes && Object.keys(item.custom_attributes).length > 0 && (
                      <div className="flex flex-wrap gap-1">
                        {Object.entries(item.custom_attributes).map(([k, v]) => (
                          <button
                            key={k}
                            type="button"
                            title="点击插入过滤条件"
                            onClick={() =>
                              insertIntoField('filter_expr', `not attr_bool("${k}")`)
                            }
                            className="inline-flex items-center px-2 py-0.5 rounded-full text-[10px] font-mono bg-butter-soft/80 hover:bg-butter border border-cocoa/40 text-cocoa cursor-pointer transition-colors"
                          >
                            {k}="{v}"
                          </button>
                        ))}
                      </div>
                    )}

                    {!item.ok ? (
                      <div className="text-xs text-[#8F2F36] bg-adzuki-soft rounded-xl p-2">
                        {item.error}
                      </div>
                    ) : item.matched ? (
                      <div className="space-y-1.5">
                        {item.title && item.title !== item.article_title && (
                          <div className="font-bold text-xs text-cocoa">群消息标题：{item.title}</div>
                        )}
                        {item.description && (
                          <div className="text-xs text-cocoa/90 whitespace-pre-wrap bg-paper rounded-xl p-2.5 border border-latte-light/70">
                            {item.description}
                          </div>
                        )}
                      </div>
                    ) : (
                      <div className="text-xs text-latte">
                        这篇文章不会发到战队群，放心写日常吧~
                      </div>
                    )}
                  </div>
                ))}
              </div>
            )}
          </div>
        </div>
      </div>

      {/* Comprehensive Tabbed Expression & LLM Documentation */}
      {showRefDrawer && (
        <section ref={docsRef} className="comic-card bg-paper p-5 space-y-4">
          <div className="flex flex-col md:flex-row md:items-center justify-between gap-3">
            <div>
              <h2 className="font-display font-bold text-lg flex items-center gap-2 text-cocoa">
                <PawPrintIcon className="w-5 h-5 text-adzuki" />
                <span>表达式文档与 LLM 摘要指南</span>
              </h2>
              <p className="text-xs text-latte mt-0.5">
                点击任意变量、常量或函数示例即可插入当前光标处 · 当前插入目标：
                <span className="font-bold text-cocoa">{ACTIVE_FIELD_LABELS[activeField]}</span>
              </p>
            </div>

            <div className="flex flex-wrap gap-1.5" role="tablist" aria-label="表达式文档分类">
              {DOC_TABS.map((tab) => (
                <button
                  key={tab.id}
                  type="button"
                  role="tab"
                  aria-selected={docTab === tab.id}
                  onClick={() => setDocTab(tab.id)}
                  className={`px-3 py-1.5 rounded-full text-xs border-2 transition-colors cursor-pointer ${
                    docTab === tab.id
                      ? 'bg-adzuki-soft border-cocoa font-bold text-cocoa'
                      : 'bg-warm border-transparent text-latte hover:text-cocoa'
                  }`}
                >
                  {tab.label}
                </button>
              ))}
            </div>
          </div>

          {/* Tab 1: Complete Recipes */}
          {docTab === 'examples' && (
            <div className="space-y-3">
              <div className="text-xs text-latte leading-relaxed bg-cream/70 border border-latte-light/80 rounded-2xl p-3">
                一条订阅规则由 <strong className="text-cocoa">筛选条件</strong>（决定推不推）、
                <strong className="text-cocoa">推送标题</strong>（选填）和{' '}
                <strong className="text-cocoa">推送简介 / LLM 摘要</strong>（选填，留空默认取文章简介并在{' '}
                {DEFAULT_DESCRIPTION_MAX_CHARS} 字以内截断）组成。只有筛选条件为真时才会继续计算标题和简介。
              </div>

              <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
                {DSL_RECIPES.map((recipe) => (
                  <div
                    key={recipe.id}
                    className="rounded-2xl border-2 border-latte-light bg-cream/60 p-4 flex flex-col justify-between gap-3"
                  >
                    <div className="space-y-2">
                      <div className="flex items-center justify-between gap-2">
                        <div className="font-display font-bold text-sm text-cocoa">{recipe.title}</div>
                        <StampBadge tone={recipe.tone}>{recipe.badge}</StampBadge>
                      </div>
                      <p className="text-xs text-latte leading-relaxed">{recipe.desc}</p>
                      <div className="space-y-1 text-[11px] font-mono bg-paper rounded-xl p-2.5 border border-latte-light/70">
                        <div>
                          <span className="text-latte">筛选：</span>
                          <span className="text-[#2C6B44] break-words">
                            {recipe.filter_expr || '(留空，全部推送)'}
                          </span>
                        </div>
                        {recipe.title_expr && (
                          <div>
                            <span className="text-latte">标题：</span>
                            <span className="text-[#3B6F9C] break-words">{recipe.title_expr}</span>
                          </div>
                        )}
                        {recipe.description_expr && (
                          <div>
                            <span className="text-latte">简介：</span>
                            <span className="text-[#8A541C] break-words">{recipe.description_expr}</span>
                          </div>
                        )}
                      </div>
                    </div>
                    <div className="flex items-center justify-between gap-2">
                      {recipe.usesLlm && !hasAnyTextPreset && boolPresets.length === 0 ? (
                        <span className="text-[11px] text-[#7A540E]">需服务器开启 LLM 预设</span>
                      ) : (
                        <span className="text-[11px] text-latte">一键填入左侧三个输入框</span>
                      )}
                      <button
                        type="button"
                        onClick={() => applyRecipe(recipe)}
                        className="px-3 py-1 rounded-full border-2 border-cocoa bg-butter-soft hover:bg-butter text-xs font-bold text-cocoa cursor-pointer"
                      >
                        填入此示例
                      </button>
                    </div>
                  </div>
                ))}
              </div>
            </div>
          )}

          {/* Tab 2: Variables & Constants */}
          {docTab === 'vars' && (
            <div className="space-y-4">
              {/* Constants / Literals */}
              <div className="space-y-2">
                <div className="text-xs font-bold text-cocoa flex items-center gap-1.5">
                  <Code2 className="w-3.5 h-3.5 text-adzuki" />
                  <span>常量与字面量</span>
                </div>
                <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-4 gap-2">
                  {DSL_CONSTANTS.map((c) => (
                    <button
                      key={c.token}
                      type="button"
                      onClick={() => insertIntoActive(c.insert)}
                      className="text-left p-2.5 rounded-2xl border border-latte-light bg-cream/60 hover:border-cocoa hover:bg-warm transition-colors cursor-pointer"
                    >
                      <div className="flex items-center justify-between gap-1.5">
                        <code className="font-mono font-bold text-xs text-[#BA5157]">{c.token}</code>
                        <span className="text-[10px] px-1.5 py-0.5 rounded-full bg-paper border border-latte-light text-latte">
                          {c.type}
                        </span>
                      </div>
                      <div className="text-[11px] text-latte mt-1 leading-relaxed">{c.desc}</div>
                    </button>
                  ))}
                </div>
              </div>

              {/* Shortcut variables */}
              <div className="space-y-2">
                <div className="text-xs font-bold text-cocoa">文章快捷变量（最常用，直接写名字即可）</div>
                <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-4 gap-2">
                  {DSL_SHORTCUT_VARS.map((v) => (
                    <button
                      key={v.token}
                      type="button"
                      onClick={() => insertIntoActive(v.token)}
                      className="text-left p-2.5 rounded-2xl border border-latte-light bg-cream/60 hover:border-cocoa hover:bg-warm transition-colors cursor-pointer"
                    >
                      <div className="flex items-center justify-between gap-1.5">
                        <code className="font-mono font-bold text-xs text-[#8A541C]">{v.token}</code>
                        <span className="text-[10px] font-mono px-1.5 py-0.5 rounded-full bg-paper border border-latte-light text-latte">
                          {v.type}
                        </span>
                      </div>
                      <div className="text-xs font-semibold text-cocoa mt-1">{v.label}</div>
                      <div className="text-[11px] text-latte mt-0.5 leading-relaxed">{v.desc}</div>
                    </button>
                  ))}
                </div>
              </div>

              {/* article.* fields */}
              <div className="space-y-2">
                <div className="text-xs font-bold text-cocoa">完整文章字段（article.*）</div>
                <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-3 gap-2">
                  {DSL_ARTICLE_VARS.map((v) => (
                    <button
                      key={v.token}
                      type="button"
                      onClick={() => insertIntoActive(v.token)}
                      className="text-left px-3 py-2 rounded-xl border border-latte-light bg-cream/50 hover:border-cocoa hover:bg-warm transition-colors cursor-pointer flex items-start justify-between gap-2"
                    >
                      <div>
                        <code className="font-mono font-semibold text-xs text-[#5A4033]">{v.token}</code>
                        <div className="text-[11px] text-latte mt-0.5">
                          <span className="text-cocoa font-medium">{v.label}</span>：{v.desc}
                        </div>
                      </div>
                      <span className="text-[10px] font-mono px-1.5 py-0.5 rounded bg-paper border border-latte-light text-latte shrink-0">
                        {v.type}
                      </span>
                    </button>
                  ))}
                </div>
              </div>

              {/* feed.* fields */}
              <div className="space-y-2">
                <div className="text-xs font-bold text-cocoa">订阅源字段（feed.*）</div>
                <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-4 gap-2">
                  {DSL_FEED_VARS.map((v) => (
                    <button
                      key={v.token}
                      type="button"
                      onClick={() => insertIntoActive(v.token)}
                      className="text-left p-2.5 rounded-2xl border border-latte-light bg-cream/50 hover:border-cocoa hover:bg-warm transition-colors cursor-pointer"
                    >
                      <div className="flex items-center justify-between gap-1.5">
                        <code className="font-mono font-bold text-xs text-[#5A4033]">{v.token}</code>
                        <span className="text-[10px] font-mono px-1.5 py-0.5 rounded-full bg-paper border border-latte-light text-latte">
                          {v.type}
                        </span>
                      </div>
                      <div className="text-xs font-semibold text-cocoa mt-1">{v.label}</div>
                      <div className="text-[11px] text-latte mt-0.5">{v.desc}</div>
                    </button>
                  ))}
                </div>
              </div>
            </div>
          )}

          {/* Tab 3: Operators & Syntax */}
          {docTab === 'syntax' && (
            <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
              {DSL_OPERATOR_GROUPS.map((group) => (
                <div
                  key={group.title}
                  className="rounded-2xl border border-latte-light bg-cream/50 p-3.5 space-y-2.5"
                >
                  <div className="font-display font-bold text-sm text-cocoa">{group.title}</div>
                  <div className="space-y-2">
                    {group.items.map((item) => (
                      <div
                        key={item.op}
                        className="rounded-xl bg-paper border border-latte-light/70 p-2.5 space-y-1"
                      >
                        <div className="flex items-center justify-between gap-2">
                          <code className="font-mono font-bold text-xs text-[#BA5157]">
                            {item.op}
                          </code>
                          {item.insert && (
                            <button
                              type="button"
                              onClick={() => insertIntoActive(item.insert!)}
                              className="text-[10px] px-2 py-0.5 rounded-full bg-warm hover:bg-adzuki-soft border border-latte-light text-cocoa cursor-pointer"
                            >
                              插入符号
                            </button>
                          )}
                        </div>
                        <p className="text-[11px] text-latte leading-relaxed">{item.desc}</p>
                        <button
                          type="button"
                          onClick={() => insertIntoActive(item.example)}
                          title="点击插入此示例"
                          className="w-full text-left font-mono text-[11px] text-[#2C6B44] bg-cream/70 hover:bg-matcha-soft/60 px-2 py-1 rounded border border-latte-light/60 break-words cursor-pointer transition-colors"
                        >
                          {item.example}
                        </button>
                      </div>
                    ))}
                  </div>
                </div>
              ))}
            </div>
          )}

          {/* Tab 4: All Built-in Functions */}
          {docTab === 'functions' && (
            <div className="space-y-3">
              <div className="flex flex-col sm:flex-row sm:items-center justify-between gap-2.5">
                <div className="flex flex-wrap gap-1.5">
                  {(['all', 'match', 'attr', 'transform', 'fetch', 'llm'] as const).map((cat) => (
                    <button
                      key={cat}
                      type="button"
                      onClick={() => setFnCategory(cat)}
                      className={`px-2.5 py-1 rounded-full text-xs border cursor-pointer transition-colors ${
                        fnCategory === cat
                          ? 'bg-butter border-cocoa font-bold text-cocoa'
                          : 'bg-warm border-latte-light text-latte hover:text-cocoa'
                      }`}
                    >
                      {FUNCTION_CATEGORY_LABELS[cat]}
                    </button>
                  ))}
                </div>

                <div className="relative w-full sm:w-56">
                  <Search className="w-3.5 h-3.5 text-latte absolute left-3 top-1/2 -translate-y-1/2 pointer-events-none" />
                  <input
                    type="text"
                    value={fnSearch}
                    onChange={(e) => setFnSearch(e.target.value)}
                    placeholder="搜索函数名或用途…"
                    aria-label="搜索内置函数"
                    className="comic-input w-full pl-8 py-1.5 text-xs"
                  />
                </div>
              </div>

              <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-3 gap-2.5">
                {filteredFunctions.map((fn) => (
                  <div
                    key={fn.name}
                    className="rounded-2xl border border-latte-light bg-cream/60 p-3 flex flex-col justify-between gap-2"
                  >
                    <div className="space-y-1">
                      <div className="flex items-start justify-between gap-1.5">
                        <code className="font-mono font-bold text-xs text-[#2F6E49] break-words">
                          {fn.signature}
                        </code>
                        <span className="text-[10px] px-1.5 py-0.5 rounded-full bg-paper border border-latte-light text-latte shrink-0">
                          {FUNCTION_CATEGORY_LABELS[fn.category]}
                        </span>
                      </div>
                      <p className="text-[11px] text-latte leading-relaxed">{fn.desc}</p>
                    </div>
                    <button
                      type="button"
                      onClick={() => insertIntoActive(fn.example)}
                      title={`点击插入到「${ACTIVE_FIELD_LABELS[activeField]}」`}
                      className="text-left font-mono text-[11px] text-[#2C6B44] bg-paper hover:bg-matcha-soft/60 px-2 py-1 rounded border border-latte-light/70 break-words cursor-pointer transition-colors"
                    >
                      {fn.example}
                    </button>
                  </div>
                ))}
              </div>

              {filteredFunctions.length === 0 && (
                <div className="text-center text-xs text-latte py-6">
                  没有匹配「{fnSearch}」的函数，换个关键词试试吧~
                </div>
              )}
            </div>
          )}

          {/* Tab 5: LLM Summarization & Smart Filtering Guide */}
          {docTab === 'llm' && (
            <div className="space-y-4">
              {/* Live server LLM status */}
              {llmPresets.length > 0 ? (
                <div className="rounded-2xl border-2 border-cocoa bg-matcha-soft/50 p-4 space-y-3">
                  <div className="flex flex-wrap items-center justify-between gap-2">
                    <div className="font-display font-bold text-sm text-cocoa flex items-center gap-1.5">
                      <Sparkles className="w-4 h-4 text-[#2C6B44]" />
                      <span>当前服务器已开启 LLM 能力（共 {llmPresets.length} 个预设）</span>
                    </div>
                    <div className="flex flex-wrap items-center gap-2 text-[11px] text-cocoa">
                      {llmMeta?.default_abstract_preset && (
                        <StampBadge tone="adzuki">
                          默认摘要：{llmMeta.default_abstract_preset}
                        </StampBadge>
                      )}
                      {llmMeta && (
                        <span className="px-2 py-0.5 rounded-full bg-paper border border-latte-light">
                          限额：单篇 {llmMeta.max_calls_per_article} 次 / 每小时{' '}
                          {llmMeta.max_calls_per_user_per_hour} 次
                        </span>
                      )}
                    </div>
                  </div>

                  <div className="grid grid-cols-1 md:grid-cols-2 lg:grid-cols-3 gap-2.5">
                    {llmPresets.map((preset) => {
                      const isBool = preset.mode === 'bool';
                      const snippet = isBool
                        ? `llm_match("${preset.name}", title, summary)`
                        : preset.is_default_abstract
                          ? 'llm_abstract(try_fetch_article() ?? plain_content)'
                          : `llm_abstract_with("${preset.name}", title, try_fetch_article() ?? plain_content)`;
                      return (
                        <div
                          key={preset.name}
                          className="rounded-xl bg-paper border border-latte-light p-3 space-y-1.5"
                        >
                          <div className="flex items-center justify-between gap-1.5">
                            <code className="font-mono font-bold text-xs text-cocoa">
                              {preset.name}
                            </code>
                            <StampBadge tone={preset.is_default_abstract ? 'adzuki' : isBool ? 'butter' : 'matcha'}>
                              {preset.is_default_abstract
                                ? '默认摘要'
                                : isBool
                                  ? '布尔过滤'
                                  : '文本摘要'}
                            </StampBadge>
                          </div>
                          {preset.description && (
                            <p className="text-[11px] text-latte leading-relaxed">
                              {preset.description}
                            </p>
                          )}
                          <button
                            type="button"
                            onClick={() =>
                              insertIntoField(isBool ? 'filter_expr' : 'description_expr', snippet)
                            }
                            className="w-full text-left font-mono text-[11px] text-[#2C6B44] bg-cream/70 hover:bg-matcha-soft/60 px-2 py-1 rounded border border-latte-light/70 break-words cursor-pointer"
                          >
                            {snippet}
                          </button>
                        </div>
                      );
                    })}
                  </div>
                </div>
              ) : (
                <div className="rounded-2xl border-2 border-[#DDA83B] bg-butter-soft/70 p-4 space-y-1.5">
                  <div className="font-display font-bold text-sm text-[#7A540E] flex items-center gap-1.5">
                    <AlertTriangle className="w-4 h-4 shrink-0" />
                    <span>当前服务器暂未配置 LLM 预设</span>
                  </div>
                  <p className="text-xs text-[#7A540E]/90 leading-relaxed">
                    目前服务器尚未配置任何 LLM 预设，因此暂时无法执行{' '}
                    <code className="font-mono">llm_abstract</code> /{' '}
                    <code className="font-mono">llm_match</code>（此时简介会自动取文章摘要并截断在{' '}
                    {DEFAULT_DESCRIPTION_MAX_CHARS} 字以内）。管理员可在「战队管理 → LLM 摘要与过滤服务配置」中直接添加服务节点与预设并热生效，此处会自动列出可用预设并可直接使用下方写法。
                  </p>
                </div>
              )}

              {/* LLM functions & best practices */}
              <div className="grid grid-cols-1 md:grid-cols-3 gap-3">
                <div className="rounded-2xl border border-latte-light bg-cream/60 p-3.5 space-y-2">
                  <div className="font-display font-bold text-sm text-cocoa">
                    1. 自动生成文章摘要（最常用）
                  </div>
                  <p className="text-xs text-latte leading-relaxed">
                    在「进阶 → 自定义推送简介」中使用{' '}
                    <code className="font-mono text-cocoa">llm_abstract(...)</code> 调用默认摘要预设。如果博客 RSS 只放了很短的片段，强烈推荐先用{' '}
                    <code className="font-mono text-cocoa">try_fetch_article()</code> 抓正文，失败时自动回退到{' '}
                    <code className="font-mono text-cocoa">plain_content</code>：
                  </p>
                  <button
                    type="button"
                    onClick={() =>
                      insertIntoField(
                        'description_expr',
                        'llm_abstract(try_fetch_article() ?? plain_content)',
                      )
                    }
                    className="w-full text-left font-mono text-[11px] text-[#2C6B44] bg-paper hover:bg-matcha-soft/60 px-2.5 py-1.5 rounded-xl border border-latte-light break-words cursor-pointer"
                  >
                    llm_abstract(try_fetch_article() ?? plain_content)
                  </button>
                </div>

                <div className="rounded-2xl border border-latte-light bg-cream/60 p-3.5 space-y-2">
                  <div className="font-display font-bold text-sm text-cocoa">
                    2. 指定命名摘要预设
                  </div>
                  <p className="text-xs text-latte leading-relaxed">
                    当管理员配置了多种风格（如中文三句话摘要、技术要点提取）时，用{' '}
                    <code className="font-mono text-cocoa">llm_abstract_with(preset, ...text)</code>{' '}
                    指定预设名，并可同时传入标题与正文作为上下文：
                  </p>
                  <button
                    type="button"
                    onClick={() =>
                      insertIntoField(
                        'description_expr',
                        'llm_abstract_with("zh_brief", title, try_fetch_article() ?? plain_content)',
                      )
                    }
                    className="w-full text-left font-mono text-[11px] text-[#2C6B44] bg-paper hover:bg-matcha-soft/60 px-2.5 py-1.5 rounded-xl border border-latte-light break-words cursor-pointer"
                  >
                    llm_abstract_with("zh_brief", title, try_fetch_article() ?? plain_content)
                  </button>
                </div>

                <div className="rounded-2xl border border-latte-light bg-cream/60 p-3.5 space-y-2">
                  <div className="font-display font-bold text-sm text-cocoa">
                    3. 用 LLM 做语义过滤（注意短路省额度）
                  </div>
                  <p className="text-xs text-latte leading-relaxed">
                    在「筛选条件」中用 <code className="font-mono text-cocoa">llm_match(preset, ...text)</code>{' '}
                    让模型返回 true/false。请务必把标签/关键词等便宜条件放在{' '}
                    <code className="font-mono text-cocoa">and</code> 前面，避免每篇文章都消耗 LLM 次数：
                  </p>
                  <button
                    type="button"
                    onClick={() =>
                      insertIntoField(
                        'filter_expr',
                        'not has_tag("生活") and llm_match("is_release", title, summary)',
                      )
                    }
                    className="w-full text-left font-mono text-[11px] text-[#2C6B44] bg-paper hover:bg-matcha-soft/60 px-2.5 py-1.5 rounded-xl border border-latte-light break-words cursor-pointer"
                  >
                    not has_tag("生活") and llm_match("is_release", title, summary)
                  </button>
                </div>
              </div>

              <div className="text-xs text-latte bg-cream/50 border border-latte-light/80 rounded-2xl p-3 space-y-1 leading-relaxed">
                <div className="font-bold text-cocoa">提示与防坑指南：</div>
                <div>
                  • <strong>短路与缓存：</strong>只有「筛选条件」通过的文章才会执行「推送简介」里的 LLM 摘要；同篇文章内多次调用相同参数的{' '}
                  <code className="font-mono">llm_*()</code> 或 <code className="font-mono">try_fetch_article()</code> 会自动命中缓存，不会重复计费。
                </div>
                <div>
                  • <strong>预览调试：</strong>规则里包含 <code className="font-mono">llm_*</code> 时，右侧「效果预览」会自动出现「快速预览模式」开关；开启时跳过真实模型调用快速校验语法，关闭后可预览真实摘要效果。
                </div>
              </div>
            </div>
          )}

          {/* Tab 6: Custom XML Namespaces & Attributes Guide */}
          {docTab === 'custom_ns' && (
            <div className="space-y-4">
              <div className="text-xs text-latte leading-relaxed bg-cream/70 border border-latte-light/80 rounded-2xl p-3 space-y-1">
                <div>
                  在 Hugo / Hexo / Astro 的 <code className="font-mono text-cocoa">atom.xml</code> 或{' '}
                  <code className="font-mono text-cocoa">rss.xml</code> 模板中声明自定义命名空间{' '}
                  <code className="font-mono text-cocoa">xmlns:rsscat="https://rsscat.buptmerak.cn/ns"</code>{' '}
                  后，即可通过 <code className="font-mono text-cocoa">rsscat:skip-push="true"</code>{' '}
                  属性或 <code className="font-mono text-cocoa">&lt;rsscat:skip-push/&gt;</code>{' '}
                  扩展标签精准控制单篇文章不推群。
                </div>
                <div>
                  推荐规则：<code className="font-mono text-cocoa">not attr_bool("skip-push")</code>
                  （未标记或值为 <code className="font-mono text-cocoa">false</code>/<code className="font-mono text-cocoa">0</code>{' '}
                  时正常推送；为 <code className="font-mono text-cocoa">true</code>/<code className="font-mono text-cocoa">1</code>/自闭合空标签时自动跳过）。
                </div>
              </div>

              <div className="grid grid-cols-1 md:grid-cols-2 gap-3">
                {CUSTOM_NS_GUIDE_SNIPPETS.map((snippet) => (
                  <div
                    key={snippet.id}
                    className="rounded-2xl border-2 border-latte-light bg-cream/60 p-4 flex flex-col justify-between gap-3"
                  >
                    <div className="space-y-2">
                      <div className="flex items-center justify-between gap-2">
                        <div className="font-display font-bold text-sm text-cocoa">
                          {snippet.title}
                        </div>
                        <StampBadge tone="matcha">{snippet.badge}</StampBadge>
                      </div>
                      <p className="text-xs text-latte leading-relaxed">{snippet.desc}</p>
                      <pre className="rounded-xl bg-paper border border-latte-light/80 p-3 text-[11px] font-mono text-cocoa overflow-x-auto whitespace-pre">
                        {snippet.xml}
                      </pre>
                    </div>
                    <div className="flex flex-wrap items-center justify-between gap-2">
                      <button
                        type="button"
                        onClick={() => handleCopySnippet(snippet.id, snippet.xml)}
                        className="inline-flex items-center gap-1 px-3 py-1 rounded-full border border-cocoa bg-paper hover:bg-butter-soft text-xs font-semibold text-cocoa cursor-pointer"
                      >
                        <Copy className="w-3 h-3" />
                        <span>{copiedSnippetId === snippet.id ? '已复制 XML' : '复制 XML 示例'}</span>
                      </button>
                      <button
                        type="button"
                        onClick={() => {
                          setFilterExpr(snippet.filter_expr);
                          say('happy', '已填入 skip-push 过滤规则，可在右侧试跑验证~', 4000);
                        }}
                        className="px-3 py-1 rounded-full border-2 border-cocoa bg-butter-soft hover:bg-butter text-xs font-bold text-cocoa cursor-pointer"
                      >
                        一键填入规则
                      </button>
                    </div>
                  </div>
                ))}
              </div>
            </div>
          )}
        </section>
      )}
    </div>
  );
};
