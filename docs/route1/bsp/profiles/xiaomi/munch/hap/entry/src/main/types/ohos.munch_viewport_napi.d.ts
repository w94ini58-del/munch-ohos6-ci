/* SPDX-License-Identifier: Apache-2.0
 * TypeScript declarations for the munch R1 sidecar viewport NAPI module
 * "munch_viewport" (/system/lib64/module/libmunch_viewport.z.so).
 *
 * Methods mirror tools/munch_viewport_napi.c napi_property_descriptor table:
 *   connectViewport(consumerSock, touchSock)
 *   disconnectViewport()
 *   getViewportStatusJson()
 */
declare module "@ohos:munch_viewport" {
  export function connectViewport(consumerSock: string, touchSock: string): boolean;

  export function disconnectViewport(): boolean;

  export function getViewportStatusJson(): string;

  const munchViewport: {
    connectViewport: typeof connectViewport;
    disconnectViewport: typeof disconnectViewport;
    getViewportStatusJson: typeof getViewportStatusJson;
  };

  export default munchViewport;
}
