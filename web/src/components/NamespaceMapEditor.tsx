import React from 'react';
import { Plus, Trash2 } from 'lucide-react';

export interface NamespaceRow {
  key: string;
  value: string;
}

export function nsMapToRows(map?: Record<string, string>): NamespaceRow[] {
  if (!map) return [];
  return Object.entries(map).map(([key, value]) => ({ key, value }));
}

export function nsRowsToMap(rows: NamespaceRow[]): Record<string, string> {
  const out: Record<string, string> = {};
  for (const row of rows) {
    const k = row.key.trim();
    const v = row.value.trim();
    if (k && v) {
      out[k] = v;
    }
  }
  return out;
}

interface NamespaceMapEditorProps {
  rows: NamespaceRow[];
  onChange: (rows: NamespaceRow[]) => void;
  helperText?: string;
}

export const NamespaceMapEditor: React.FC<NamespaceMapEditorProps> = ({
  rows,
  onChange,
  helperText = '如果直接用 attr_bool("skip-push") 或与 XML 一致的前缀 attr_bool("rsscat:skip-push")，无需填写此项；仅当你想把固定别名绑定到特定 Namespace URI 时才需配置。',
}) => {
  const updateRow = (index: number, patch: Partial<NamespaceRow>) => {
    const next = rows.map((row, idx) => (idx === index ? { ...row, ...patch } : row));
    onChange(next);
  };

  const removeRow = (index: number) => {
    onChange(rows.filter((_, idx) => idx !== index));
  };

  const addRow = () => {
    onChange([...rows, { key: '', value: '' }]);
  };

  return (
    <div className="space-y-2">
      <p className="text-[11px] text-latte leading-relaxed">{helperText}</p>
      <div className="space-y-2">
        {rows.map((row, idx) => (
          <div key={idx} className="flex flex-col sm:flex-row gap-2 sm:items-center">
            <input
              type="text"
              className="comic-input text-xs font-mono sm:w-36"
              value={row.key}
              onChange={(e) => updateRow(idx, { key: e.target.value })}
              placeholder="别名，如 rsscat"
              aria-label={`命名空间别名 ${idx + 1}`}
            />
            <input
              type="text"
              className="comic-input text-xs font-mono flex-1"
              value={row.value}
              onChange={(e) => updateRow(idx, { value: e.target.value })}
              placeholder="Namespace URI，如 https://rsscat.buptmerak.cn/ns"
              aria-label={`命名空间 URI ${idx + 1}`}
            />
            <button
              type="button"
              onClick={() => removeRow(idx)}
              className="p-1.5 rounded-xl border border-latte-light text-latte hover:text-adzuki-dark hover:bg-adzuki-soft cursor-pointer self-end sm:self-center"
              aria-label={`删除命名空间映射 ${idx + 1}`}
            >
              <Trash2 className="w-3.5 h-3.5" />
            </button>
          </div>
        ))}
      </div>
      <div className="flex flex-wrap items-center gap-2">
        <button
          type="button"
          onClick={addRow}
          className="inline-flex items-center gap-1 px-2.5 py-1 rounded-full text-[11px] border border-cocoa bg-paper hover:bg-butter-soft text-cocoa font-semibold cursor-pointer"
        >
          <Plus className="w-3 h-3" />
          <span>添加命名空间映射</span>
        </button>
        {rows.length === 0 && (
          <button
            type="button"
            onClick={() => onChange([{ key: 'rsscat', value: 'https://rsscat.buptmerak.cn/ns' }])}
            className="inline-flex items-center gap-1 px-2.5 py-1 rounded-full text-[11px] border border-latte-light bg-cream hover:bg-matcha-soft text-cocoa cursor-pointer"
          >
            + 填入 rsscat 示例
          </button>
        )}
      </div>
    </div>
  );
};
