import React, { useState } from 'react';
import { NavLink, Outlet, useNavigate } from 'react-router-dom';
import {
  Bell,
  BookMarked,
  Crown,
  Filter,
  LogOut,
  Send,
  User as UserIcon,
} from 'lucide-react';
import { useAuth } from '@/auth/AuthContext';
import { AzukiCharacter } from '@/mascot/AzukiCharacter';
import { FloatingMascot } from '@/mascot/FloatingMascot';
import { useMascot } from '@/mascot/MascotContext';
import { ComicButton, StampBadge } from './ui';

export const AppShell: React.FC = () => {
  const { user, logout } = useAuth();
  const { pack } = useMascot();
  const navigate = useNavigate();
  const [menuOpen, setMenuOpen] = useState(false);

  const memberNavItems = [
    { to: '/feeds', label: '我的博客', icon: BookMarked, accent: 'bg-adzuki-soft' },
    { to: '/dsl', label: '过滤规则', icon: Filter, accent: 'bg-butter-soft' },
    { to: '/deliveries', label: '推送记录', icon: Bell, accent: 'bg-rain-soft' },
  ];

  const handleLogout = async () => {
    setMenuOpen(false);
    await logout();
    navigate('/login', { replace: true });
  };

  return (
    <div className="min-h-screen flex flex-col">
      {/* Floating Cat-Tree Notebook Top Bar */}
      <header className="sticky top-0 z-30 pt-3 px-3 sm:px-6">
        <div className="max-w-6xl mx-auto comic-card bg-paper/95 backdrop-blur-sm px-3 sm:px-5 py-2.5 flex items-center justify-between gap-3">
          {/* Brand */}
          <NavLink to="/feeds" className="flex items-center gap-2.5 shrink-0 group">
            <div className="w-10 h-10 rounded-2xl border-2 border-cocoa bg-warm flex items-center justify-center overflow-hidden shadow-[2px_2px_0px_#4A352A] group-hover:-rotate-6 transition-transform">
              <AzukiCharacter mood="avatar" customUrl={pack.avatar} animated={false} className="w-9 h-9 p-0.5" />
            </div>
            <div className="leading-tight hidden sm:block">
              <div className="font-display font-bold text-lg text-cocoa tracking-wide">
                小豆泥催更站
              </div>
              <div className="text-[11px] text-latte">战队博客群推送</div>
            </div>
          </NavLink>

          {/* Index-tab navigation */}
          <nav className="flex items-center gap-1 sm:gap-2 overflow-x-auto py-0.5">
            {memberNavItems.map((item) => {
              const Icon = item.icon;
              return (
                <NavLink
                  key={item.to}
                  to={item.to}
                  className={({ isActive }) =>
                    `inline-flex items-center gap-1.5 px-3 sm:px-3.5 py-1.5 rounded-full text-xs sm:text-sm font-semibold border-2 transition-all whitespace-nowrap ${
                      isActive
                        ? `${item.accent} border-cocoa text-cocoa shadow-[2px_2px_0px_#4A352A] -translate-y-0.5`
                        : 'border-transparent text-latte hover:text-cocoa hover:bg-warm'
                    }`
                  }
                >
                  <Icon className="w-4 h-4 stroke-[2.2]" />
                  <span>{item.label}</span>
                </NavLink>
              );
            })}
            {user?.role === 'admin' && (
              <>
                <NavLink
                  to="/webhooks"
                  className={({ isActive }) =>
                    `inline-flex items-center gap-1.5 px-3 sm:px-3.5 py-1.5 rounded-full text-xs sm:text-sm font-semibold border-2 transition-all whitespace-nowrap ${
                      isActive
                        ? 'bg-matcha-soft border-cocoa text-cocoa shadow-[2px_2px_0px_#4A352A] -translate-y-0.5'
                        : 'border-transparent text-latte hover:text-cocoa hover:bg-matcha-soft/60'
                    }`
                  }
                >
                  <Send className="w-4 h-4 stroke-[2.2] text-[#2C6B44]" />
                  <span>群推送设置</span>
                </NavLink>
                <NavLink
                  to="/admin"
                  className={({ isActive }) =>
                    `inline-flex items-center gap-1.5 px-3 sm:px-3.5 py-1.5 rounded-full text-xs sm:text-sm font-semibold border-2 transition-all whitespace-nowrap ${
                      isActive
                        ? 'bg-butter border-cocoa text-cocoa shadow-[2px_2px_0px_#4A352A] -translate-y-0.5'
                        : 'border-transparent text-latte hover:text-cocoa hover:bg-butter-soft/70'
                    }`
                  }
                >
                  <Crown className="w-4 h-4 stroke-[2.2] text-[#B87C10]" />
                  <span>战队管理</span>
                </NavLink>
              </>
            )}
          </nav>

          {/* User badge popover */}
          <div className="relative shrink-0">
            <button
              type="button"
              onClick={() => setMenuOpen((v) => !v)}
              className="flex items-center gap-2 pl-1.5 pr-3 py-1 rounded-full border-2 border-cocoa bg-warm hover:bg-adzuki-soft transition-colors cursor-pointer"
              aria-label="用户菜单"
            >
              {user?.avatar_url ? (
                <img
                  src={user.avatar_url}
                  alt={user.display_name || user.email}
                  className="w-7 h-7 rounded-full border border-cocoa object-cover"
                />
              ) : (
                <div className="w-7 h-7 rounded-full border border-cocoa bg-adzuki-soft flex items-center justify-center">
                  <UserIcon className="w-4 h-4 text-adzuki-dark" />
                </div>
              )}
              <span className="text-xs font-semibold max-w-[96px] truncate hidden md:inline">
                {user?.display_name || user?.email || '队员'}
              </span>
            </button>

            {menuOpen && (
              <>
                <div
                  className="fixed inset-0 z-30"
                  onClick={() => setMenuOpen(false)}
                  aria-hidden="true"
                />
                <div className="absolute right-0 mt-2 w-68 z-40 comic-card bg-paper p-4 space-y-3">
                  <div className="flex items-start justify-between gap-2">
                    <div className="min-w-0">
                      <div className="font-display font-bold text-base truncate">
                        {user?.display_name || '队员'}
                      </div>
                      <div className="text-xs text-latte truncate">{user?.email || user?.subject}</div>
                    </div>
                    <StampBadge tone={user?.role === 'admin' ? 'butter' : 'adzuki'}>
                      {user?.role === 'admin' ? '管理员' : '队员'}
                    </StampBadge>
                  </div>

                  <p className="rounded-xl bg-warm/80 border border-latte-light/70 p-3 text-xs text-latte leading-relaxed">
                    在这里登记你的个人博客，发了新的 Writeup 或学习笔记会自动推送到战队群。
                  </p>

                  <ComicButton
                    variant="secondary"
                    size="sm"
                    className="w-full"
                    onClick={handleLogout}
                  >
                    <LogOut className="w-3.5 h-3.5" />
                    <span>退出登录</span>
                  </ComicButton>
                </div>
              </>
            )}
          </div>
        </div>
      </header>

      {/* Main notebook canvas */}
      <main className="flex-1 w-full max-w-6xl mx-auto px-4 sm:px-6 pt-6 pb-28">
        <Outlet />
      </main>

      <FloatingMascot />
    </div>
  );
};
