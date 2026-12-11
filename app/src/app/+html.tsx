// Web only: the HTML shell of the static export (app.baggd.co). headNodes and bodyNodes carry the
// styles and script tags Expo adds, so they must be rendered.
import type { PropsWithChildren } from 'react';
import { ScrollViewStyleReset, useServerDocumentContext } from 'expo-router/html';

const css = `
:root { color-scheme: dark; }
html, body { background: #0e1116; color: #e8edf3; margin: 0; }
body { font: 15px/1.45 system-ui, -apple-system, 'Segoe UI', Roboto, sans-serif; -webkit-font-smoothing: antialiased; }
button:focus-visible, input:focus-visible, [role='button']:focus-visible, [role='radio']:focus-visible, [role='switch']:focus-visible {
  outline: 2px solid #3fb6ff; outline-offset: 2px;
}
`;

export default function Root({ children }: PropsWithChildren) {
  const { htmlAttributes, bodyAttributes, headNodes, bodyNodes } = useServerDocumentContext();
  return (
    <html lang="en" {...htmlAttributes}>
      <head>
        <meta charSet="utf-8" />
        <meta httpEquiv="X-UA-Compatible" content="IE=edge" />
        <meta name="viewport" content="width=device-width, initial-scale=1, shrink-to-fit=no" />
        <meta name="theme-color" content="#0e1116" />
        <meta
          name="description"
          content="Bluetooth controller for Air Lift Performance 3P/3H and DOWN air suspension manifolds."
        />
        <title>baggd</title>
        <ScrollViewStyleReset />
        <style dangerouslySetInnerHTML={{ __html: css }} />
        {headNodes}
      </head>
      <body {...bodyAttributes}>
        {children}
        {bodyNodes}
      </body>
    </html>
  );
}
