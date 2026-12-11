import path from 'node:path';
import type { NextConfig } from 'next';

const repoRoot = path.join(__dirname, '..');
// GitHub Pages serves the site from /<repo-name>/. Set GITHUB_PAGES=true for that build.
const basePath = process.env.GITHUB_PAGES === 'true' ? '/baggd-universal-air-suspension-controller' : '';

const nextConfig: NextConfig = {
  output: 'export',
  basePath,
  assetPrefix: basePath || undefined,
  images: { unoptimized: true },
  trailingSlash: true,
  // baggd-ble is consumed as TypeScript source from ../packages/baggd-ble
  transpilePackages: ['baggd-ble'],
  turbopack: { root: repoRoot },
  outputFileTracingRoot: repoRoot,
};

export default nextConfig;
