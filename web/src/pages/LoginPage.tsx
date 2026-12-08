import React from 'react';
import { Navigate, useSearchParams } from 'react-router-dom';
import { motion } from 'motion/react';
import { BookMarked, Filter, MessageSquareHeart } from 'lucide-react';
import { api } from '@/api/client';
import { useAuth } from '@/auth/AuthContext';
import { AzukiCharacter } from '@/mascot/AzukiCharacter';
import { useMascot } from '@/mascot/MascotContext';
import { ComicButton, PawPrintIcon, StampBadge } from '@/components/ui';

export const LoginPage: React.FC = () => {
  const { isAuthenticated, isLoading } = useAuth();
  const { pack } = useMascot();
  const [params] = useSearchParams();

  if (!isLoading && isAuthenticated) {
    const next = params.get('redirect') || '/feeds';
    return <Navigate to={next.startsWith('/') ? next : '/feeds'} replace />;
  }

  const redirectTarget = params.get('redirect') || '/feeds';
  const authError = params.get('error');

  const handleLogin = () => {
    window.location.assign(api.loginUrl(redirectTarget));
  };

  return (
    <div className="min-h-screen flex items-center justify-center px-4 py-10 relative overflow-hidden">
      {/* Subtle decorative CTF notebook stickers */}
      <div className="hidden lg:block absolute top-14 left-12 -rotate-6 comic-card bg-butter-soft px-4 py-2 text-xs font-display text-cocoa">
        Writeup · 学习笔记
      </div>
      <div className="hidden lg:block absolute bottom-16 right-16 rotate-6 comic-card bg-matcha-soft px-4 py-2 text-xs font-display text-cocoa">
        发新文啦，来群里聊聊！
      </div>

      <motion.div
        initial={{ opacity: 0, y: 18 }}
        animate={{ opacity: 1, y: 0 }}
        transition={{ type: 'spring', stiffness: 280, damping: 24 }}
        className="w-full max-w-xl"
      >
        {/* Main cover card */}
        <div className="comic-card washi-tape bg-paper px-6 sm:px-10 pt-10 pb-8 text-center relative">
          <div className="flex justify-center mb-2">
            <StampBadge tone="adzuki">
              <PawPrintIcon className="w-3.5 h-3.5" />
              <span>小豆泥催更站 · 战队博客群推送</span>
            </StampBadge>
          </div>

          {/* Speech Bubble */}
          <motion.div
            initial={{ scale: 0.9, opacity: 0 }}
            animate={{ scale: 1, opacity: 1 }}
            transition={{ delay: 0.12, type: 'spring', stiffness: 360, damping: 22 }}
            className="comic-bubble inline-block px-6 py-4 mt-3 mb-5 max-w-md"
          >
            <h1 className="font-display font-bold text-2xl sm:text-3xl text-cocoa leading-snug">
              {authError ? '喵？登录好像没成功…' : '人，猫想看你的 blog。'}
            </h1>
            <p className="text-xs sm:text-sm text-latte mt-1.5 leading-relaxed">
              {authError
                ? `登录未完成：${authError}`
                : '登记你的个人博客，发了新文章自动推送到战队群聊，和大家一起看、一起讨论！'}
            </p>
            <div
              className="absolute -bottom-3 left-1/2 -translate-x-1/2 w-5 h-5 bg-white border-r-[2.5px] border-b-[2.5px] border-cocoa rotate-45"
              aria-hidden="true"
            />
          </motion.div>

          {/* Centerpiece Xiaodouni illustration */}
          <div className="flex justify-center -mb-2">
            <AzukiCharacter
              mood={authError ? 'wet' : 'welcome'}
              customUrl={pack[authError ? 'wet' : 'welcome']}
              className="w-48 h-44 sm:w-56 sm:h-52"
            />
          </div>

          {/* Desk edge line */}
          <div className="h-1.5 rounded-full bg-cocoa/90 mx-4 mb-6" />

          {/* Big Adzuki Paw Login Button */}
          <div className="flex flex-col items-center gap-3">
            <ComicButton
              variant="primary"
              size="lg"
              onClick={handleLogin}
              disabled={isLoading}
              className="w-full sm:w-auto min-w-[240px] text-base font-display"
            >
              <PawPrintIcon className="w-5 h-5" />
              <span>{isLoading ? '正在核对身份…' : '登录登记我的博客'}</span>
            </ComicButton>
            <span className="text-xs text-latte">
              使用战队账号登录，即可添加和管理你自己的博客
            </span>
          </div>
        </div>

        {/* 3 tilted cards below the cover */}
        <div className="grid grid-cols-1 sm:grid-cols-3 gap-3 mt-6">
          <div className="comic-card bg-adzuki-soft/75 p-3.5 sm:-rotate-2">
            <div className="flex items-center gap-1.5 font-display font-bold text-sm text-cocoa">
              <BookMarked className="w-4 h-4 text-adzuki-dark" />
              <span>登记个人博客</span>
            </div>
            <p className="text-xs text-latte mt-1 leading-relaxed">
              填上博客地址就行，写完新 Writeup 或学习笔记会自动同步，不用手动转发。
            </p>
          </div>
          <div className="comic-card bg-butter-soft/85 p-3.5 sm:rotate-1">
            <div className="flex items-center gap-1.5 font-display font-bold text-sm text-cocoa">
              <MessageSquareHeart className="w-4 h-4 text-[#B87C10]" />
              <span>群里一起讨论</span>
            </div>
            <p className="text-xs text-latte mt-1 leading-relaxed">
              新文章第一时间发到战队 QQ 群，新老队员都能看到，一起交流思路。
            </p>
          </div>
          <div className="comic-card bg-matcha-soft/80 p-3.5 sm:rotate-2">
            <div className="flex items-center gap-1.5 font-display font-bold text-sm text-cocoa">
              <Filter className="w-4 h-4 text-[#2C6B44]" />
              <span>生活日常不上群</span>
            </div>
            <p className="text-xs text-latte mt-1 leading-relaxed">
              不想把生活随笔发到群里？加一条简单过滤条件，只分享你想发的内容。
            </p>
          </div>
        </div>
      </motion.div>
    </div>
  );
};
