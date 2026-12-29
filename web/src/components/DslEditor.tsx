import React, { useEffect, useMemo, useRef } from 'react';
import { EditorState, type Extension } from '@codemirror/state';
import { EditorView, keymap, placeholder as cmPlaceholder } from '@codemirror/view';
import { defaultKeymap, history, historyKeymap } from '@codemirror/commands';
import {
  StreamLanguage,
  HighlightStyle,
  syntaxHighlighting,
  bracketMatching,
} from '@codemirror/language';
import {
  autocompletion,
  type Completion,
  type CompletionContext,
} from '@codemirror/autocomplete';
import { linter, type Diagnostic } from '@codemirror/lint';
import { tags } from '@lezer/highlight';
import type { DslReference, DslValidationIssue } from '@/api/types';

// Custom lightweight tokenizer for rsscat's Formula/CEL-style DSL
const rsscatDslLanguage = StreamLanguage.define({
  token(stream) {
    if (stream.eatSpace()) return null;

    // Backtick template string
    if (stream.peek() === '`') {
      stream.next();
      while (!stream.eol()) {
        const ch = stream.next();
        if (ch === '\\') {
          stream.next();
        } else if (ch === '`') {
          break;
        }
      }
      return 'string';
    }

    // Quoted string
    if (stream.peek() === '"' || stream.peek() === "'") {
      const q = stream.next();
      while (!stream.eol()) {
        const ch = stream.next();
        if (ch === '\\') {
          stream.next();
        } else if (ch === q) {
          break;
        }
      }
      return 'string';
    }

    // Numbers
    if (stream.match(/^\d+(\.\d+)?/)) {
      return 'number';
    }

    // Operators
    if (stream.match(/^(\?\?|&&|\|\||==|!=|<=|>=|[+\-*/%<>!?:])/)) {
      return 'operator';
    }

    // Identifiers & keywords
    if (stream.match(/^[A-Za-z_][A-Za-z0-9_]*/)) {
      const word = stream.current();
      if (['and', 'or', 'not', 'in'].includes(word)) return 'keyword';
      if (['true', 'false', 'null'].includes(word)) return 'atom';
      if (['article', 'feed', 'title', 'link', 'summary', 'content', 'plain_content', 'author', 'authors', 'tags', 'attrs'].includes(word)) {
        return 'variableName';
      }
      if (stream.peek() === '(') return 'function';
      return 'propertyName';
    }

    stream.next();
    return null;
  },
});

const azukiHighlightStyle = HighlightStyle.define([
  { tag: tags.keyword, color: '#BA5157', fontWeight: '700' },
  { tag: tags.operator, color: '#D6686E', fontWeight: '700' },
  { tag: tags.function(tags.variableName), color: '#2F6E49', fontWeight: '600' },
  { tag: tags.variableName, color: '#8A541C', fontWeight: '600' },
  { tag: tags.propertyName, color: '#5A4033' },
  { tag: tags.string, color: '#3B6F9C' },
  { tag: tags.number, color: '#9D4C84' },
  { tag: tags.atom, color: '#BA5157', fontWeight: '600' },
]);

export interface DslEditorHandle {
  insertAtCursor: (snippet: string) => void;
}

interface DslEditorProps {
  value: string;
  onChange: (value: string) => void;
  placeholder?: string;
  reference?: DslReference;
  issues?: DslValidationIssue[];
  editorRef?: React.MutableRefObject<DslEditorHandle | null>;
}

export const DslEditor: React.FC<DslEditorProps> = ({
  value,
  onChange,
  placeholder = '',
  reference,
  issues = [],
  editorRef,
}) => {
  const hostRef = useRef<HTMLDivElement | null>(null);
  const viewRef = useRef<EditorView | null>(null);
  const onChangeRef = useRef(onChange);
  const issuesRef = useRef(issues);
  const referenceRef = useRef(reference);

  onChangeRef.current = onChange;
  issuesRef.current = issues;
  referenceRef.current = reference;

  const completions = useMemo<Completion[]>(() => {
    const list: Completion[] = [];
    const ref = reference;
    if (!ref) return list;

    for (const v of ref.variables?.shortcuts ?? []) {
      list.push({ label: v, type: 'variable', detail: '文章常用信息' });
    }
    for (const v of ref.variables?.article ?? []) {
      list.push({ label: v, type: 'property', detail: '文章字段' });
    }
    for (const v of ref.variables?.feed ?? []) {
      list.push({ label: v, type: 'property', detail: '博客字段' });
    }
    for (const fn of ref.functions ?? []) {
      list.push({
        label: fn.name,
        apply: `${fn.name}()`,
        type: 'function',
        detail: fn.signature,
        info: fn.description,
      });
    }
    for (const preset of ref.llm?.presets ?? []) {
      list.push({
        label: `"${preset.name}"`,
        type: 'constant',
        detail: `LLM 预设 (${preset.mode === 'bool' ? '分类' : '摘要'})`,
        info: preset.description || undefined,
      });
    }
    for (const kw of ['and', 'or', 'not', 'in', 'not in', 'true', 'false', 'null']) {
      list.push({ label: kw, type: 'keyword', detail: '关键字 / 常量' });
    }
    list.push({
      label: 'not attr_bool("skip-push")',
      type: 'snippet',
      detail: '跳过带 skip-push 标记的文章',
    });
    return list;
  }, [reference]);

  const completionsRef = useRef(completions);
  completionsRef.current = completions;

  useEffect(() => {
    if (!hostRef.current) return;

    const completeSource = (ctx: CompletionContext) => {
      const word = ctx.matchBefore(/[A-Za-z0-9_."]+/);
      if (!word || (word.from === word.to && !ctx.explicit)) return null;
      return {
        from: word.from,
        options: completionsRef.current,
      };
    };

    const backendLinter = linter((view) => {
      const doc = view.state.doc;
      const diags: Diagnostic[] = [];
      for (const iss of issuesRef.current) {
        const lineNum = Math.min(Math.max(1, iss.line || 1), doc.lines);
        const lineObj = doc.line(lineNum);
        const colOffset = Math.max(0, (iss.column || 1) - 1);
        const from = Math.min(lineObj.from + colOffset, lineObj.to);
        const to = Math.min(Math.max(from + 1, from), doc.length);
        diags.push({
          from,
          to,
          severity: iss.severity === 'warning' ? 'warning' : 'error',
          message: iss.message,
        });
      }
      return diags;
    });

    const extensions: Extension[] = [
      history(),
      bracketMatching(),
      keymap.of([...defaultKeymap, ...historyKeymap]),
      rsscatDslLanguage,
      syntaxHighlighting(azukiHighlightStyle),
      autocompletion({ override: [completeSource] }),
      backendLinter,
      EditorView.lineWrapping,
      cmPlaceholder(placeholder),
      EditorView.updateListener.of((update) => {
        if (update.docChanged) {
          onChangeRef.current(update.state.doc.toString());
        }
      }),
    ];

    const view = new EditorView({
      state: EditorState.create({
        doc: value,
        extensions,
      }),
      parent: hostRef.current,
    });

    viewRef.current = view;

    if (editorRef) {
      editorRef.current = {
        insertAtCursor(snippet: string) {
          const sel = view.state.selection.main;
          view.dispatch({
            changes: { from: sel.from, to: sel.to, insert: snippet },
            selection: { anchor: sel.from + snippet.length },
          });
          view.focus();
        },
      };
    }

    return () => {
      view.destroy();
      viewRef.current = null;
      if (editorRef) editorRef.current = null;
    };
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [placeholder]);

  // Sync external value changes (e.g. clicking preset example or switching feed)
  useEffect(() => {
    const view = viewRef.current;
    if (!view) return;
    const current = view.state.doc.toString();
    if (current !== value) {
      view.dispatch({
        changes: { from: 0, to: current.length, insert: value },
      });
    }
  }, [value]);

  return <div ref={hostRef} className="w-full" />;
};
