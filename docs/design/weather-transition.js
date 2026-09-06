/**
 * @schema 2.11
 * @input phase: number = 0.5
 */
const t = Math.max(0, Math.min(1, pencil.input.phase));
const q = 1 - Math.pow(1 - t, 3);
return [
  {type: 'icon', name: '离场的晴天图标', library: 'lucide', icon: 'sun',
   x: (pencil.width - 80) / 2 - 8 * q, y: (pencil.height - 80) / 2,
   width: 80, height: 80, fill: '#FFFFFF', opacity: 1 - q},
  {type: 'icon', name: '入场的雨天图标', library: 'lucide', icon: 'cloud-rain',
   x: (pencil.width - 80) / 2 + 8 * (1 - q), y: (pencil.height - 80) / 2,
   width: 80, height: 80, fill: '#FFFFFF', opacity: q}
];
