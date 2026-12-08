export function formatEpoch(epochSec: number | null | undefined): string {
  if (!epochSec) return '尚未记录';
  const d = new Date(epochSec * 1000);
  const pad = (n: number) => String(n).padStart(2, '0');
  return `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}`;
}

export function formatRelativeEpoch(epochSec: number | null | undefined): string {
  if (!epochSec) return '从未';
  const diff = Math.floor(Date.now() / 1000) - epochSec;
  if (diff < 0) {
    const ahead = Math.abs(diff);
    if (ahead < 60) return `${ahead} 秒后`;
    if (ahead < 3600) return `${Math.ceil(ahead / 60)} 分钟后`;
    return `${Math.ceil(ahead / 3600)} 小时后`;
  }
  if (diff < 60) return '刚刚';
  if (diff < 3600) return `${Math.floor(diff / 60)} 分钟前`;
  if (diff < 86400) return `${Math.floor(diff / 3600)} 小时前`;
  return `${Math.floor(diff / 86400)} 天前`;
}

export function formatInterval(seconds: number): string {
  if (seconds < 60) return `每 ${seconds} 秒`;
  if (seconds % 3600 === 0) return `每 ${seconds / 3600} 小时`;
  if (seconds % 60 === 0) return `每 ${seconds / 60} 分钟`;
  return `每 ${seconds} 秒`;
}

export function extractDomain(url: string): string {
  try {
    return new URL(url).hostname;
  } catch {
    return url;
  }
}

export function prettyJson(raw: string): string {
  try {
    return JSON.stringify(JSON.parse(raw), null, 2);
  } catch {
    return raw;
  }
}
