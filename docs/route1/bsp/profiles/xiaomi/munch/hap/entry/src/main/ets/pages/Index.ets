/* SPDX-License-Identifier: Apache-2.0
 * Index.ets — XComponent 页面占位（G5）。
 * XComponent id 与 napi 侧 OH_NATIVE_XCOMPONENT_OBJ 解包对应；
 * 原生帧挂接在 libmunch_viewport.z.so 内完成，本页面只持有组件容器。
 */
import { XComponent } from "@ohos:arkui";

@Entry
@Component
struct Index {
  build() {
    XComponent({
      id: "munchViewportXc",
      type: "surface",
      libraryname: "munch_viewport"
    })
      .width("100%")
      .height("100%")
  }
}
