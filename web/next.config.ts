import path from 'node:path';
import type { NextConfig } from 'next';

const repoRoot = path.join(__dirname, '..');

// Static export, served from the root of https://app.baggd.co (GitHub Pages, see public/CNAME).
const nextConfig: NextConfig = {
  output: 'export',
  images: { unoptimized: true },
  trailingSlash: true,
  // baggd-ble is consumed as TypeScript source from ../packages/baggd-ble
  transpilePackages: ['baggd-ble'],
  turbopack: { root: repoRoot },
  outputFileTracingRoot: repoRoot,
};

export default nextConfig;
