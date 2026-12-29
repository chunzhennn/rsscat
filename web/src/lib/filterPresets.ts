export interface FilterPreset {
  id: 'all' | 'skip_push' | 'no_life' | 'ctf_only' | 'exclude_diary';
  label: string;
  shortDesc: string;
  filter_expr: string;
}

export const CTF_FILTER_PRESETS: FilterPreset[] = [
  {
    id: 'all',
    label: '全部文章都推送',
    shortDesc: '博客里的每一篇新文章都会推送到群里',
    filter_expr: '',
  },
  {
    id: 'skip_push',
    label: '识别 skip-push 标记跳过',
    shortDesc: '当文章在 RSS/Atom 中带有 skip-push 自定义属性或扩展标签时自动跳过推送',
    filter_expr: 'not attr_bool("skip-push")',
  },
  {
    id: 'no_life',
    label: '跳过生活 / 日常文章',
    shortDesc: '过滤带「生活 / 日常 / 随笔」标签或标题含日常碎碎念的文章',
    filter_expr:
      'not (has_tag("生活") or has_tag("日常") or has_tag("随笔") or icontains(title, "日常") or icontains(title, "碎碎念"))',
  },
  {
    id: 'ctf_only',
    label: '仅推 CTF / Writeup',
    shortDesc: '只把题解、CTF 方向或技术类文章推送到群聊',
    filter_expr:
      'has_tag("CTF") or has_tag("Writeup") or has_tag("技术") or matches(title, "(?i)ctf|writeup|pwn|web|crypto|reverse|misc|题解")',
  },
  {
    id: 'exclude_diary',
    label: '排除随笔与年终总结',
    shortDesc: '跳过标题包含「日记 / 随笔 / 游记 / 总结」的文章',
    filter_expr: 'not matches(title, "(?i)日记|随笔|游记|年终总结")',
  },
];

export function matchFilterPreset(expr: string): FilterPreset['id'] | 'custom' {
  const normalized = expr.trim();
  for (const p of CTF_FILTER_PRESETS) {
    if (p.filter_expr.trim() === normalized) {
      return p.id;
    }
  }
  return 'custom';
}
