/* SPDX-License-Identifier: Apache-2.0
 * EntryAbility.ets — munch viewport HAP 入口占位（G5）。
 * TODO(G5): 原生桥库 libmunch_viewport.z.so 在 sidecar 内加载后，
 * XComponent 表面由 napi 模块 OnSurfaceCreated 接管（参照
 * paeonia-core/device-parts/control-center/app/hap/entry/src/main/ets/entryability/）。
 */
import UIAbility from "@ohos:app.ability.UIAbility";

export default class EntryAbility extends UIAbility {
  onCreate(want: any, launchParam: any): void {
    // TODO(G5): 读取 want 参数，通知宿主桥视口已就绪
  }

  onDestroy(): void {
    // TODO(G5): 断开 viewport_consumer.sock / viewport_touch.sock
  }
}
