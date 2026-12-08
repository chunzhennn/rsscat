import React, { useState } from 'react';
import { motion } from 'motion/react';
import { ChevronDown, Heart, Sparkles } from 'lucide-react';
import { AzukiCharacter } from './AzukiCharacter';
import { useMascot } from './MascotContext';

export const FloatingMascot: React.FC = () => {
  const { mood, message, pack, petCount, pet } = useMascot();
  const [minimized, setMinimized] = useState(false);

  if (minimized) {
    return (
      <div className="fixed bottom-5 right-5 z-40">
        <button
          type="button"
          onClick={() => setMinimized(false)}
          className="comic-btn bg-butter-soft hover:bg-butter px-3.5 py-2 text-sm text-cocoa flex items-center gap-2"
          title="呼唤小豆泥"
        >
          <Sparkles className="w-4 h-4 text-adzuki" />
          <span className="font-display">叫醒小豆泥</span>
        </button>
      </div>
    );
  }

  return (
    <div className="fixed bottom-4 right-4 z-40 flex flex-col items-end pointer-events-none max-w-[300px]">
      <motion.div
        key={message}
        initial={{ opacity: 0.3, y: 5, scale: 0.96 }}
        animate={{ opacity: 1, y: 0, scale: 1 }}
        transition={{ type: 'spring', stiffness: 450, damping: 28 }}
        className="comic-bubble pointer-events-auto px-4 py-2.5 mb-2 text-sm leading-relaxed text-cocoa font-display"
      >
        <div className="flex items-start justify-between gap-2">
          <span>{message}</span>
          <button
            type="button"
            onClick={() => setMinimized(true)}
            className="text-latte hover:text-cocoa shrink-0 p-0.5 rounded-full cursor-pointer"
            title="让小豆泥先去纸箱里躲一会"
            aria-label="收起小豆泥"
          >
            <ChevronDown className="w-4 h-4" />
          </button>
        </div>
        <div
          className="absolute -bottom-2.5 right-10 w-4 h-4 bg-white border-r-[2.5px] border-b-[2.5px] border-cocoa rotate-45"
          aria-hidden="true"
        />
      </motion.div>

      <motion.button
        type="button"
        onClick={pet}
        whileHover={{ scale: 1.06, rotate: -2 }}
        whileTap={{ scale: 0.93, rotate: 3 }}
        className="pointer-events-auto relative cursor-pointer focus:outline-none"
        title="摸摸小豆泥"
        aria-label="摸摸小豆泥"
      >
        {petCount > 0 && mood === 'love' && (
          <motion.span
            key={petCount}
            initial={{ opacity: 1, y: 8, scale: 0.6 }}
            animate={{ opacity: 0, y: -34, scale: 1.2 }}
            transition={{ duration: 0.85, ease: 'easeOut' }}
            className="absolute -top-2 left-4 pointer-events-none text-adzuki"
            aria-hidden="true"
          >
            <Heart className="w-5 h-5 fill-adzuki" />
          </motion.span>
        )}
        <AzukiCharacter mood={mood} customUrl={pack[mood]} className="w-28 h-24 sm:w-32 sm:h-28" />
        <span className="sr-only">已摸猫 {petCount} 次</span>
      </motion.button>
    </div>
  );
};
