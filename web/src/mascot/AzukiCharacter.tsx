import React from 'react';
import { motion } from 'motion/react';
import { DEFAULT_MASCOT_ASSETS, type MascotMood } from './types';

interface AzukiCharacterProps {
  mood: MascotMood;
  className?: string;
  customUrl?: string;
  animated?: boolean;
}

/**
 * Authentic Siamese cat Xiaodouni (小豆泥 / あずきさん) character renderer
 * backed by official Nobeko artwork PNGs in /mascot/*.png with lively per-mood CSS + spring motion.
 */
export const AzukiCharacter: React.FC<AzukiCharacterProps> = ({
  mood,
  className = 'w-32 h-32',
  customUrl,
  animated = true,
}) => {
  const src = customUrl || DEFAULT_MASCOT_ASSETS[mood] || DEFAULT_MASCOT_ASSETS.idle;

  if (!animated) {
    return (
      <img
        src={src}
        alt={`小豆泥 (${mood})`}
        className={`${className} object-contain select-none`}
        draggable={false}
      />
    );
  }

  return (
    <motion.div
      key={`${mood}-${src}`}
      initial={{ opacity: 0.4, scale: 0.9 }}
      animate={{ opacity: 1, scale: 1 }}
      transition={{ type: 'spring', stiffness: 420, damping: 24 }}
      className="inline-flex items-center justify-center"
    >
      <img
        src={src}
        alt={`小豆泥 (${mood})`}
        className={`${className} azuki-anim-${mood} object-contain select-none drop-shadow-[0_3px_0_rgba(74,53,42,0.16)]`}
        draggable={false}
      />
    </motion.div>
  );
};
