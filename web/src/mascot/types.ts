export type MascotMood =
  | 'welcome'
  | 'idle'
  | 'empty'
  | 'sniff'
  | 'curious'
  | 'think'
  | 'happy'
  | 'angry'
  | 'wet'
  | 'love'
  | 'avatar'
  | 'ok';

export type MascotPackManifest = Partial<Record<MascotMood, string>>;

export const DEFAULT_MASCOT_ASSETS: Record<MascotMood, string> = {
  welcome: '/mascot/welcome.png',
  idle: '/mascot/idle.png',
  empty: '/mascot/empty.png',
  sniff: '/mascot/sniff.png',
  curious: '/mascot/curious.png',
  think: '/mascot/think.png',
  happy: '/mascot/happy.png',
  angry: '/mascot/angry.png',
  wet: '/mascot/wet.png',
  love: '/mascot/love.png',
  avatar: '/mascot/avatar.png',
  ok: '/mascot/ok.png',
};

export const PET_LINES: string[] = [
  '呼噜呼噜~',
  '今天暖风机很舒服，猫心情不错，准你继续摸。',
  '累了就歇一会，喝口水晒晒太阳，有灵感的时候再慢慢写~',
  '猫在旁边打个盹，等你哪天发新文了再悄悄推到群里。',
  '生活碎碎念不想发群里？设条过滤规则就行，猫嘴很严的。',
  '哪怕只是记下一点点小收获也很棒，猫会乖乖帮大家收着！',
];
