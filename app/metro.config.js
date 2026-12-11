// Metro config: the app consumes ../packages/baggd-ble as TypeScript source (a file: dependency,
// symlinked into node_modules), so Metro has to watch that folder too. Modules always resolve from
// this app's node_modules, so there is only one copy of react.
const path = require('path');
const { getDefaultConfig } = require('expo/metro-config');

const projectRoot = __dirname;
const config = getDefaultConfig(projectRoot);

config.watchFolders = [...(config.watchFolders ?? []), path.resolve(projectRoot, '../packages/baggd-ble')];
config.resolver.nodeModulesPaths = [path.resolve(projectRoot, 'node_modules')];

module.exports = config;
