import React from 'react';
import * as Dialog from '@radix-ui/react-dialog';
import * as Switch from '@radix-ui/react-switch';
import { X } from 'lucide-react';

export type ButtonVariant = 'primary' | 'secondary' | 'butter' | 'ghost' | 'danger';

interface ComicButtonProps extends React.ButtonHTMLAttributes<HTMLButtonElement> {
  variant?: ButtonVariant;
  size?: 'sm' | 'md' | 'lg';
}

const VARIANT_CLASSES: Record<ButtonVariant, string> = {
  primary: 'bg-adzuki text-white hover:bg-adzuki-dark',
  secondary: 'bg-paper text-cocoa hover:bg-warm',
  butter: 'bg-butter text-cocoa hover:bg-[#f2c355]',
  ghost: 'bg-transparent border-transparent shadow-none hover:bg-warm text-cocoa',
  danger: 'bg-rain-soft text-cocoa hover:bg-[#dce6f2]',
};

const SIZE_CLASSES = {
  sm: 'px-3 py-1.5 text-xs gap-1.5',
  md: 'px-4 py-2 text-sm gap-2',
  lg: 'px-6 py-3 text-base gap-2.5',
};

export const ComicButton: React.FC<ComicButtonProps> = ({
  variant = 'secondary',
  size = 'md',
  className = '',
  children,
  ...rest
}) => {
  const base =
    variant === 'ghost'
      ? 'rounded-full font-semibold transition-colors inline-flex items-center justify-center whitespace-nowrap cursor-pointer disabled:opacity-50'
      : 'comic-btn inline-flex items-center justify-center whitespace-nowrap';
  return (
    <button
      className={`${base} ${VARIANT_CLASSES[variant]} ${SIZE_CLASSES[size]} ${className}`}
      {...rest}
    >
      {children}
    </button>
  );
};

export const StampBadge: React.FC<{
  tone?: 'matcha' | 'adzuki' | 'butter' | 'rain' | 'warm';
  children: React.ReactNode;
  className?: string;
}> = ({ tone = 'warm', children, className = '' }) => {
  const tones = {
    matcha: 'bg-matcha-soft text-[#2C6B44] border-[#5EAD7A]',
    adzuki: 'bg-adzuki-soft text-[#9B3B41] border-[#D6686E]',
    butter: 'bg-butter-soft text-[#865F12] border-[#DDA83B]',
    rain: 'bg-rain-soft text-[#3B5978] border-[#6E8FB2]',
    warm: 'bg-warm text-cocoa border-latte-light',
  };
  return (
    <span
      className={`inline-flex items-center gap-1 px-2.5 py-0.5 text-xs font-semibold rounded-full border-[1.5px] ${tones[tone]} ${className}`}
    >
      {children}
    </span>
  );
};

export const PawSwitch: React.FC<{
  checked: boolean;
  onCheckedChange: (checked: boolean) => void;
  label?: string;
  description?: string;
  disabled?: boolean;
}> = ({ checked, onCheckedChange, label, description, disabled }) => (
  <label className={`flex items-center justify-between gap-3 ${disabled ? 'opacity-55' : 'cursor-pointer'}`}>
    {(label || description) && (
      <div className="min-w-0">
        {label && <div className="text-sm font-semibold text-cocoa">{label}</div>}
        {description && <div className="text-xs text-latte">{description}</div>}
      </div>
    )}
    <Switch.Root
      checked={checked}
      onCheckedChange={onCheckedChange}
      disabled={disabled}
      className="w-12 h-7 rounded-full border-2 border-cocoa bg-warm data-[state=checked]:bg-adzuki transition-colors relative shrink-0 cursor-pointer disabled:cursor-not-allowed"
    >
      <Switch.Thumb className="block w-5 h-5 rounded-full bg-white border-2 border-cocoa transition-transform translate-x-0.5 data-[state=checked]:translate-x-[22px]" />
    </Switch.Root>
  </label>
);

export const ComicModal: React.FC<{
  open: boolean;
  onOpenChange: (open: boolean) => void;
  title: string;
  subtitle?: string;
  maxWidthClass?: string;
  children: React.ReactNode;
}> = ({ open, onOpenChange, title, subtitle, maxWidthClass = 'max-w-2xl', children }) => (
  <Dialog.Root open={open} onOpenChange={onOpenChange}>
    <Dialog.Portal>
      <Dialog.Overlay className="fixed inset-0 z-50 bg-[#4A352A]/35 backdrop-blur-[2px]" />
      <Dialog.Content
        className={`fixed left-1/2 top-1/2 z-50 -translate-x-1/2 -translate-y-1/2 w-[calc(100vw-2rem)] ${maxWidthClass} max-h-[88vh] flex flex-col comic-card bg-paper p-0 overflow-hidden focus:outline-none`}
      >
        <div className="flex items-start justify-between gap-4 px-6 py-4 bg-warm/70 border-b-2 border-cocoa">
          <div>
            <Dialog.Title className="font-display text-xl font-bold text-cocoa">
              {title}
            </Dialog.Title>
            {subtitle && (
              <Dialog.Description className="text-xs text-latte mt-0.5">
                {subtitle}
              </Dialog.Description>
            )}
          </div>
          <Dialog.Close asChild>
            <button
              type="button"
              className="p-1.5 rounded-full border-2 border-cocoa bg-paper hover:bg-adzuki-soft text-cocoa cursor-pointer"
              aria-label="关闭"
            >
              <X className="w-4 h-4" />
            </button>
          </Dialog.Close>
        </div>
        <div className="overflow-y-auto p-6">{children}</div>
      </Dialog.Content>
    </Dialog.Portal>
  </Dialog.Root>
);

export const PawPrintIcon: React.FC<{ className?: string }> = ({ className = 'w-4 h-4' }) => (
  <svg viewBox="0 0 24 24" fill="currentColor" className={className} aria-hidden="true">
    <ellipse cx="12" cy="15.5" rx="4.5" ry="3.8" />
    <circle cx="6.2" cy="10.2" r="2.1" />
    <circle cx="10" cy="7.4" r="2.1" />
    <circle cx="14" cy="7.4" r="2.1" />
    <circle cx="17.8" cy="10.2" r="2.1" />
  </svg>
);
