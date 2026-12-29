import type { DslFunctionSpec } from '@/api/types';

export interface DslVarDoc {
  token: string;
  type: 'string' | 'list<string>' | 'number' | 'map<string, string>';
  label: string;
  desc: string;
}

export interface DslConstantDoc {
  token: string;
  insert: string;
  type: string;
  desc: string;
}

export interface DslOperatorItem {
  op: string;
  insert?: string;
  desc: string;
  example: string;
}

export interface DslOperatorGroup {
  title: string;
  items: DslOperatorItem[];
}

export type DslFunctionCategory = 'match' | 'attr' | 'transform' | 'fetch' | 'llm';

export interface DslFunctionDoc {
  name: string;
  category: DslFunctionCategory;
  signature: string;
  desc: string;
  example: string;
}

export interface DslRecipe {
  id: string;
  title: string;
  badge: string;
  tone: 'adzuki' | 'matcha' | 'butter' | 'warm';
  desc: string;
  filter_expr: string;
  title_expr: string;
  description_expr: string;
  usesLlm?: boolean;
}

export const DEFAULT_DESCRIPTION_MAX_CHARS = 500;

export const DSL_CONSTANTS: DslConstantDoc[] = [
  { token: 'true', insert: 'true', type: '布尔常量', desc: '真值，表示匹配 / 放行。' },
  { token: 'false', insert: 'false', type: '布尔常量', desc: '假值，表示跳过 / 过滤。' },
  {
    token: 'null',
    insert: 'null',
    type: '空值常量',
    desc: '空值（列表越界也会返回 null），常配合 ?? 做兜底。',
  },
  {
    token: '"..." / \'...\'',
    insert: '"关键词"',
    type: '字符串字面量',
    desc: '双引号或单引号字符串，支持 \\n、\\t、\\"、\\\\ 转义。',
  },
  {
    token: '`...${expr}...`',
    insert: '`[${feed.title}] ${title}`',
    type: '模板字符串',
    desc: '反引号字符串，可在 ${...} 内嵌入任意变量或表达式。',
  },
  {
    token: '500 / 3.14',
    insert: '500',
    type: '数字常量',
    desc: '支持整数与浮点数，可用于字数限制、长度与字数比较。',
  },
  {
    token: '["CTF", "Web"]',
    insert: '["CTF", "Web"]',
    type: '列表字面量',
    desc: '方括号定义列表，支持正负下标访问（如 tags[0]、tags[-1]）。',
  },
  {
    token: '// 或 # 注释',
    insert: '// 说明备注\n',
    type: '单行注释',
    desc: '行内 // 或 # 后面的内容会被忽略，方便给复杂规则写备注。',
  },
];

export const DSL_SHORTCUT_VARS: DslVarDoc[] = [
  { token: 'title', type: 'string', label: '文章标题', desc: '等同于 article.title' },
  { token: 'link', type: 'string', label: '文章链接', desc: '等同于 article.link' },
  {
    token: 'summary',
    type: 'string',
    label: '文章简介',
    desc: '已去除 HTML 的简介（RSS 无简介时自动回退为正文纯文本）',
  },
  {
    token: 'plain_content',
    type: 'string',
    label: '正文纯文本',
    desc: '优先取文章正文并去除 HTML 后的纯文本，适合过滤、截断和 LLM 摘要',
  },
  { token: 'content', type: 'string', label: '原始 HTML 正文', desc: 'Feed 提供的原始正文内容' },
  { token: 'tags', type: 'list<string>', label: '文章标签列表', desc: '分类/标签数组，可配合 has_tag() 或 in' },
  { token: 'author', type: 'string', label: '主作者', desc: '首位作者名称' },
  { token: 'authors', type: 'list<string>', label: '全部作者列表', desc: '可用 join(authors, ", ") 拼接' },
  {
    token: 'attrs',
    type: 'map<string, string>',
    label: '自定义属性字典',
    desc: '文章自定义 XML 属性与扩展标签字典，可通过 attrs["skip-push"] 或 attr_bool("skip-push") 读取',
  },
];

export const DSL_ARTICLE_VARS: DslVarDoc[] = [
  { token: 'article.id', type: 'string', label: '文章唯一 ID', desc: 'Feed 条目的 guid / id' },
  { token: 'article.title', type: 'string', label: '文章标题', desc: '同快捷变量 title' },
  { token: 'article.link', type: 'string', label: '文章链接', desc: '同快捷变量 link' },
  { token: 'article.summary', type: 'string', label: '文章简介', desc: '同快捷变量 summary' },
  { token: 'article.plain_content', type: 'string', label: '正文纯文本', desc: '同快捷变量 plain_content' },
  { token: 'article.content', type: 'string', label: '原始正文', desc: '同快捷变量 content' },
  { token: 'article.author', type: 'string', label: '主作者', desc: '同快捷变量 author' },
  { token: 'article.authors', type: 'list<string>', label: '作者列表', desc: '同快捷变量 authors' },
  { token: 'article.tags', type: 'list<string>', label: '标签列表', desc: '同快捷变量 tags' },
  {
    token: 'article.attrs',
    type: 'map<string, string>',
    label: '自定义属性字典',
    desc: '同快捷变量 attrs，支持 attrs["rsscat:skip-push"] 下标访问',
  },
  {
    token: 'article.namespaces',
    type: 'map<string, string>',
    label: '文章命名空间映射',
    desc: '文章自定义属性或扩展节点关联的 XML 命名空间（prefix -> URI）',
  },
  { token: 'article.published_at', type: 'string', label: '发布时间', desc: 'ISO / Feed 发布时间字符串' },
  { token: 'article.updated_at', type: 'string', label: '更新时间', desc: 'Feed 更新时间字符串' },
  { token: 'article.word_count', type: 'number', label: '正文词数', desc: '按空白切分的正文词数估算' },
];

export const DSL_FEED_VARS: DslVarDoc[] = [
  { token: 'feed.title', type: 'string', label: '博客名称', desc: '订阅源名称，常用于标题前缀' },
  { token: 'feed.url', type: 'string', label: '订阅地址', desc: '当前 RSS / Atom 的 URL' },
  { token: 'feed.link', type: 'string', label: '博客主页', desc: '订阅源对应的网站主页链接' },
  { token: 'feed.language', type: 'string', label: '站点语言', desc: 'Feed 声明的语言代码（如 zh-CN、en）' },
  {
    token: 'feed.attrs',
    type: 'map<string, string>',
    label: '频道自定义属性',
    desc: '博客频道级（<channel> / <feed>）自定义属性与扩展标签字典',
  },
  {
    token: 'feed.namespaces',
    type: 'map<string, string>',
    label: '声明的命名空间',
    desc: 'Feed 根节点声明的自定义 XML 命名空间（prefix -> URI）',
  },
];

export const DSL_OPERATOR_GROUPS: DslOperatorGroup[] = [
  {
    title: '逻辑运算（支持短路求值）',
    items: [
      {
        op: 'and / &&',
        insert: ' and ',
        desc: '逻辑与；左侧为假时不会继续计算右侧（适合放在 llm_match 前面省额度）',
        example: 'not has_tag("生活") and icontains(title, "writeup")',
      },
      {
        op: 'or / ||',
        insert: ' or ',
        desc: '逻辑或；左侧为真时短路返回 true',
        example: 'has_tag("CTF") or has_tag("Pwn")',
      },
      {
        op: 'not / !',
        insert: 'not ',
        desc: '逻辑非，对布尔结果取反',
        example: 'not icontains(title, "日常")',
      },
    ],
  },
  {
    title: '比较与包含',
    items: [
      {
        op: '==  !=  <  <=  >  >=',
        desc: '相等与大小比较（数字按数值比，字符串按字典序比）',
        example: 'len(plain_content) > 200',
      },
      {
        op: 'in / not in',
        insert: ' in ',
        desc: '检查元素是否在列表中，或子串是否在字符串中（区分大小写）',
        example: '"CTF" in tags and "广告" not in title',
      },
    ],
  },
  {
    title: '空值回退、条件与拼接',
    items: [
      {
        op: 'a ?? b',
        insert: ' ?? ',
        desc: '空值/空串/空列表兜底运算符；左侧为空时才计算右侧',
        example: 'try_fetch_article() ?? plain_content',
      },
      {
        op: 'cond ? a : b',
        insert: ' ?  : ',
        desc: '三元条件表达式，按条件返回不同标题或简介',
        example: 'has_tag("CTF") ? `[CTF] ${title}` : title',
      },
      {
        op: '+  -  *  /  %',
        desc: '算术运算；+ 两端有字符串时会自动做字符串拼接',
        example: '"[" + feed.title + "] " + title',
      },
    ],
  },
  {
    title: '索引、方法链与执行规则',
    items: [
      {
        op: 'list[i] / list[-1]',
        insert: 'tags[0]',
        desc: '支持正负索引访问列表，越界安全返回 null（可配合 ??）',
        example: 'tags[0] ?? "未分类"',
      },
      {
        op: 'map["key"] / "key" in attrs',
        insert: 'attrs["rsscat:skip-push"]',
        desc: '通过字符串键访问自定义属性字典，键不存在返回 null；也支持 in 判断键是否存在。',
        example: '("rsscat:skip-push" in attrs) ? attrs["rsscat:skip-push"] : "false"',
      },
      {
        op: 'x.fn(...)',
        desc: '任意内置函数都支持方法链写法，等价于 fn(x, ...)',
        example: 'plain_content.trim().truncate(500)',
      },
      {
        op: '执行顺序与缓存',
        desc: '仅当筛选条件返回真时才会计算标题和简介；同篇文章内 fetch_article() 与相同参数的 llm_*() 会自动缓存复用。',
        example: 'llm_abstract(try_fetch_article() ?? plain_content)',
      },
    ],
  },
];

export const FUNCTION_CATEGORY_LABELS: Record<DslFunctionCategory | 'all', string> = {
  all: '全部函数',
  match: '文本匹配',
  attr: '自定义属性与 NS',
  transform: '文本处理',
  fetch: '网页抓取',
  llm: 'LLM 摘要与判断',
};

const BUILTIN_FUNCTION_META: Record<
  string,
  { category: DslFunctionCategory; desc: string; example?: string }
> = {
  contains: {
    category: 'match',
    desc: '检查字符串是否包含子串（区分大小写）、列表是否包含指定元素，或属性字典是否包含指定键。',
    example: 'contains(title, "Writeup")',
  },
  icontains: {
    category: 'match',
    desc: '忽略大小写检查字符串是否包含子串，过滤关键词最常用。',
    example: 'icontains(title, "ctf")',
  },
  starts_with: {
    category: 'match',
    desc: '检查字符串是否以指定前缀开头。',
    example: 'starts_with(title, "[WP]")',
  },
  ends_with: {
    category: 'match',
    desc: '检查字符串是否以指定后缀结尾。',
    example: 'ends_with(link, ".html")',
  },
  matches: {
    category: 'match',
    desc: '使用 PCRE2 正则表达式匹配文本（在正则开头加 (?i) 可忽略大小写）。',
    example: 'matches(title, "(?i)ctf|writeup|pwn|web")',
  },
  has_tag: {
    category: 'match',
    desc: '忽略大小写检查文章 tags 中是否包含某个标签/分类。',
    example: 'has_tag("CTF")',
  },
  attr: {
    category: 'attr',
    desc: '读取文章自定义 XML 属性或扩展节点文本（支持 attr(name) 或 attr(ns, name)），不存在返回 null。',
    example: 'attr("rsscat:topic") ?? "未分类"',
  },
  has_attr: {
    category: 'attr',
    desc: '检查文章是否存在指定自定义属性或扩展节点（忽略属性值真假）。',
    example: 'has_attr("rsscat", "draft")',
  },
  attr_bool: {
    category: 'attr',
    desc: '按 XML 布尔语义读取自定义属性（true/1/yes/自闭合空标签为真，false/0/no/缺失为假）。',
    example: 'not attr_bool("skip-push")',
  },
  attr_list: {
    category: 'attr',
    desc: '当文章包含多个同名自定义扩展标签时返回列表 list<string>（无匹配返回 []）。',
    example: 'contains(attr_list("rsscat:audience"), "public")',
  },
  feed_attr: {
    category: 'attr',
    desc: '读取博客频道级（<channel> / <feed>）自定义属性或扩展节点文本，不存在返回 null。',
    example: 'feed_attr("rsscat:tier")',
  },
  has_feed_attr: {
    category: 'attr',
    desc: '检查博客频道级是否存在指定自定义属性或扩展节点。',
    example: 'has_feed_attr("rsscat:verified")',
  },
  truncate: {
    category: 'transform',
    desc: '按 UTF-8 字符数（字数）安全截断文本，超出时自动追加 "..."。留空简介时系统也会默认按 500 字截断。',
    example: 'truncate(plain_content, 500)',
  },
  strip_html: {
    category: 'transform',
    desc: '移除 HTML 标签并解码 HTML 实体，得到干净纯文本。',
    example: 'strip_html(content)',
  },
  trim: {
    category: 'transform',
    desc: '去掉字符串首尾空白字符与换行。',
    example: 'trim(title)',
  },
  lower: {
    category: 'transform',
    desc: '将 ASCII 字母转为小写。',
    example: 'lower(author)',
  },
  upper: {
    category: 'transform',
    desc: '将 ASCII 字母转为大写。',
    example: 'upper(feed.language)',
  },
  replace: {
    category: 'transform',
    desc: '把文本中所有匹配到的旧子串替换为新字符串。',
    example: 'replace(title, "[草稿] ", "")',
  },
  len: {
    category: 'transform',
    desc: '返回列表的元素个数、属性字典的键值对数量，或字符串的字节长度。',
    example: 'len(tags) > 0',
  },
  join: {
    category: 'transform',
    desc: '用指定分隔符把列表拼接为字符串。',
    example: 'join(tags, ", ")',
  },
  coalesce: {
    category: 'transform',
    desc: '依次检查多个参数，返回第一个非 null 且非空的值。',
    example: 'coalesce(summary, plain_content, title)',
  },
  str: {
    category: 'transform',
    desc: '把任意类型的值（数字、布尔、列表等）转为字符串。',
    example: 'str(article.word_count)',
  },
  fetch_article: {
    category: 'fetch',
    desc: '请求文章原网页并提取正文纯文本（每篇文章只抓取一次；抓取失败会报错中断）。',
    example: 'llm_abstract(fetch_article())',
  },
  try_fetch_article: {
    category: 'fetch',
    desc: '与 fetch_article() 相同，但抓取失败时静默返回空串，推荐与 ?? 搭配做回退。',
    example: 'try_fetch_article() ?? plain_content',
  },
  llm_abstract: {
    category: 'llm',
    desc: '使用服务端配置的默认 LLM 摘要预设，对传入的一段或多段文本生成中文/精简摘要。',
    example: 'llm_abstract(try_fetch_article() ?? plain_content)',
  },
  llm_abstract_with: {
    category: 'llm',
    desc: '指定某个服务端 LLM 文本预设名称，对传入文本生成摘要。',
    example: 'llm_abstract_with("zh_brief", title, try_fetch_article() ?? plain_content)',
  },
  llm_match: {
    category: 'llm',
    desc: '调用服务端配置的布尔分类 LLM 预设判断文章是否符合条件，返回 true/false（建议放在普通条件和 and 之后以短路省额度）。',
    example: 'not has_tag("生活") and llm_match("is_release", title, summary)',
  },
};

const FALLBACK_FUNCTIONS: DslFunctionSpec[] = [
  { name: 'contains', signature: 'contains(text_or_list_or_map, sub)', description: '', example: 'contains(title, "Writeup")' },
  { name: 'icontains', signature: 'icontains(text, sub)', description: '', example: 'icontains(title, "ctf")' },
  { name: 'starts_with', signature: 'starts_with(text, prefix)', description: '', example: 'starts_with(title, "[WP]")' },
  { name: 'ends_with', signature: 'ends_with(text, suffix)', description: '', example: 'ends_with(link, ".html")' },
  { name: 'matches', signature: 'matches(text, regex)', description: '', example: 'matches(title, "(?i)ctf|writeup")' },
  { name: 'has_tag', signature: 'has_tag(tag)', description: '', example: 'has_tag("CTF")' },
  { name: 'attr', signature: 'attr(name) / attr(ns, name)', description: '', example: 'attr("rsscat:topic") ?? "未分类"' },
  { name: 'has_attr', signature: 'has_attr(name) / has_attr(ns, name)', description: '', example: 'has_attr("rsscat", "draft")' },
  { name: 'attr_bool', signature: 'attr_bool(name) / attr_bool(ns, name)', description: '', example: 'not attr_bool("skip-push")' },
  { name: 'attr_list', signature: 'attr_list(name) / attr_list(ns, name)', description: '', example: 'contains(attr_list("rsscat:audience"), "public")' },
  { name: 'feed_attr', signature: 'feed_attr(name) / feed_attr(ns, name)', description: '', example: 'feed_attr("rsscat:tier")' },
  { name: 'has_feed_attr', signature: 'has_feed_attr(name) / has_feed_attr(ns, name)', description: '', example: 'has_feed_attr("rsscat:verified")' },
  { name: 'truncate', signature: 'truncate(text, max_chars)', description: '', example: 'truncate(plain_content, 500)' },
  { name: 'strip_html', signature: 'strip_html(html)', description: '', example: 'strip_html(content)' },
  { name: 'trim', signature: 'trim(text)', description: '', example: 'trim(title)' },
  { name: 'lower', signature: 'lower(text)', description: '', example: 'lower(author)' },
  { name: 'upper', signature: 'upper(text)', description: '', example: 'upper(feed.language)' },
  { name: 'replace', signature: 'replace(text, old, new)', description: '', example: 'replace(title, "[草稿] ", "")' },
  { name: 'len', signature: 'len(text_or_list_or_map)', description: '', example: 'len(tags) > 0' },
  { name: 'join', signature: 'join(list, separator)', description: '', example: 'join(tags, ", ")' },
  { name: 'coalesce', signature: 'coalesce(a, b, ...)', description: '', example: 'coalesce(summary, plain_content, title)' },
  { name: 'str', signature: 'str(value)', description: '', example: 'str(article.word_count)' },
  { name: 'fetch_article', signature: 'fetch_article()', description: '', example: 'llm_abstract(fetch_article())' },
  { name: 'try_fetch_article', signature: 'try_fetch_article()', description: '', example: 'try_fetch_article() ?? plain_content' },
  { name: 'llm_abstract', signature: 'llm_abstract(...text)', description: '', example: 'llm_abstract(try_fetch_article() ?? plain_content)' },
  { name: 'llm_abstract_with', signature: 'llm_abstract_with(preset, ...text)', description: '', example: 'llm_abstract_with("zh_brief", title, try_fetch_article() ?? plain_content)' },
  { name: 'llm_match', signature: 'llm_match(preset, ...text)', description: '', example: 'llm_match("is_release", title, summary)' },
];

export function buildFunctionDocs(apiFunctions?: DslFunctionSpec[]): DslFunctionDoc[] {
  const source = apiFunctions && apiFunctions.length > 0 ? apiFunctions : FALLBACK_FUNCTIONS;
  return source.map((fn) => {
    const meta = BUILTIN_FUNCTION_META[fn.name];
    return {
      name: fn.name,
      category: meta?.category ?? (fn.name.startsWith('llm_') ? 'llm' : 'transform'),
      signature: fn.signature,
      desc: meta?.desc ?? fn.description,
      example: meta?.example ?? fn.example,
    };
  });
}

export const DSL_RECIPES: DslRecipe[] = [
  {
    id: 'skip-life',
    title: '屏蔽生活日常，只发技术文章',
    badge: '最常用',
    tone: 'adzuki',
    desc: '跳过带「生活/日常/随笔」标签或标题含日常碎碎念的博文，简介默认控制在 500 字以内。',
    filter_expr:
      'not (has_tag("生活") or has_tag("日常") or has_tag("随笔") or icontains(title, "日常") or icontains(title, "碎碎念"))',
    title_expr: '',
    description_expr: '',
  },
  {
    id: 'skip-push-custom-attr',
    title: '按文章自定义 skip-push 属性静默跳过',
    badge: '自定义 NS',
    tone: 'matcha',
    desc: '配合博客 RSS/Atom 中的 rsscat:skip-push="true" 属性或 <rsscat:skip-push/> 标签，精准控制单篇文章不发群。',
    filter_expr: 'not attr_bool("skip-push")',
    title_expr: '',
    description_expr: '',
  },
  {
    id: 'ctf-prefix-500',
    title: '只推 CTF / Writeup + 博客名前缀 + 500 字简介',
    badge: '群推送推荐',
    tone: 'matcha',
    desc: '匹配 CTF/题解文章，群消息标题带上博客名，并将简介显式截断在 500 字以内。',
    filter_expr:
      'has_tag("CTF") or has_tag("Writeup") or matches(title, "(?i)ctf|writeup|pwn|web|crypto|reverse|misc|题解")',
    title_expr: '`[${feed.title}] ${trim(title)}`',
    description_expr: 'truncate(coalesce(summary, plain_content), 500)',
  },
  {
    id: 'llm-auto-abstract',
    title: 'LLM 自动抓取全文并生成摘要',
    badge: 'LLM 摘要',
    tone: 'butter',
    desc: '用默认 LLM 预设总结文章重点；先尝试抓取原网页全文，抓不到时自动回退到 RSS 正文。',
    filter_expr: 'not has_tag("生活")',
    title_expr: '`[${feed.title}] ${trim(title)}`',
    description_expr: 'llm_abstract(try_fetch_article() ?? plain_content)',
    usesLlm: true,
  },
  {
    id: 'llm-named-preset',
    title: '指定 LLM 预设生成结构化摘要',
    badge: 'LLM 预设',
    tone: 'butter',
    desc: '把预设名替换为服务端配置的 text 预设（如 zh_brief），同时传入标题与正文效果更好。',
    filter_expr: '',
    title_expr: '',
    description_expr: 'llm_abstract_with("zh_brief", title, try_fetch_article() ?? plain_content)',
    usesLlm: true,
  },
  {
    id: 'llm-smart-filter',
    title: '先普通条件初筛，再 LLM 语义判定',
    badge: 'LLM 过滤',
    tone: 'warm',
    desc: '利用 and 短路：先排除明显无关标签，只有通过初筛的文章才调用 llm_match 判定，省额度又精准。',
    filter_expr: 'not has_tag("生活") and llm_match("is_release", title, summary)',
    title_expr: '',
    description_expr: 'truncate(plain_content, 500)',
    usesLlm: true,
  },
];

export interface CustomNsGuideSnippet {
  id: string;
  title: string;
  badge: string;
  desc: string;
  xml: string;
  filter_expr: string;
}

export const CUSTOM_NS_GUIDE_SNIPPETS: CustomNsGuideSnippet[] = [
  {
    id: 'atom-attr',
    title: 'Atom 1.0 属性写法（推荐）',
    badge: 'Atom 1.0',
    desc: '在 <feed> 声明 xmlns:rsscat，并在不想推送到群的 <entry> 上加上 rsscat:skip-push="true"。Hexo/Hugo 可在文章 Frontmatter 里加 skip_push: true 再由模板输出。',
    xml: `<feed xmlns="http://www.w3.org/2005/Atom" xmlns:rsscat="https://rsscat.buptmerak.cn/ns">
  <entry rsscat:skip-push="true" rsscat:topic="life">
    <id>https://alice.blog/posts/weekend</id>
    <title>周末随记</title>
    <updated>2026-04-12T10:00:00Z</updated>
  </entry>
</feed>`,
    filter_expr: 'not attr_bool("skip-push")',
  },
  {
    id: 'rss2-attr-or-elem',
    title: 'RSS 2.0 属性或扩展子元素写法',
    badge: 'RSS 2.0',
    desc: '同时支持 <item rsscat:skip-push="true"> 属性写法，以及 <rsscat:skip-push>true</rsscat:skip-push> 或自闭合 <rsscat:skip-push/> 标签写法。',
    xml: `<rss version="2.0" xmlns:rsscat="https://rsscat.buptmerak.cn/ns">
  <channel>
    <title>Alice Blog</title>
    <item rsscat:skip-push="true">
      <title>日常碎碎念</title>
      <link>https://alice.blog/diary-1</link>
    </item>
    <item>
      <title>草稿（子标签写法）</title>
      <link>https://alice.blog/draft-2</link>
      <rsscat:skip-push/>
    </item>
  </channel>
</rss>`,
    filter_expr: 'not attr_bool("skip-push")',
  },
];

