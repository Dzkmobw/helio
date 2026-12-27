# Helio 内嵌 AI 编曲助手：总文档

- 日期：2026-12-22
- 代码基线：`helio/`，Muzik 分支 `3fd7a39bd`（上游 helio-fm/helio-sequencer 的提交，比上游最新落后 12 个提交）
- 界面草图：`helio-ai-agent-mock.svg`（单独的图片文件）
- 说明：全部结论来自阅读源码，没有改动代码，也没有在 Mac 上编译运行。只能在运行时确认的点集中在第四部分第 6 节。

本文由之前的四份文档合并而成：

| 部分 | 内容 | 原文档 |
|---|---|---|
| 第一部分 | 代码基线、窗口（UI 层）扫描结果 | `helio-ai-arranger-plan.md` 的第 2、3 节和附录 |
| 第二部分 | 总体设计：界面、Agent 运行时、工具、撤销、音频、`run_command`、存储、改动清单、测试、里程碑、待决定的问题 | `helio-ai-agent-design.md` |
| 第三部分 | 人能做的所有操作，以及 AI 能不能做 | `helio-ai-action-inventory.md` |
| 第四部分 | 每个工具对照源码后的实现规格 | `helio-ai-tool-spec.md` |

旧计划里"把 Agent 放在外部 Python 进程、聊天窗口放在 Helio 外面"的方案已经被第二部分的设计取代（原因见第二部分第 0 节），所以旧计划的第 4–8 节没有收进来。各部分的节号互相独立，引用其他部分时写成"第二部分 5.2"这种形式。

## 目录

- 第一部分　现状与窗口扫描
- 第二部分　总体设计
- 第三部分　操作清单与 AI 覆盖情况
- 第四部分　工具实现规格（对照源码）
- 附录　关键文件索引

---

## 第一部分　现状与窗口扫描

### 1. 代码基线

| 项目 | 结论 |
|---|---|
| Muzik 分支 | HEAD `3fd7a39bd`（2026-09-11）本身就是上游的提交，**没有 Muzik 独有的提交**。更正：上一轮我说 Muzik 有 Ivan Spoda 的 2 个独有提交，这不对，那两个提交上游也有。 |
| 上游最新 | helio-fm/helio-sequencer `a458d9505`（2026-11-18），比 Muzik 多 12 个提交，其中 3 个和脚本有关。Muzik 是上游的祖先，可以直接快进合并，没有冲突。 |
| 对比方式 | 工作区里原来的 `helio-sequencer` 文件夹已经不在了，我用 `git fetch <上游URL> HEAD` 把上游提交拉进 `helio` 仓库做对比。这只写入了对象和 `FETCH_HEAD`，没有改分支和配置。 |
| JUCE | helio-fm 维护的分支，版本 7.0.2（`ThirdParty/JUCE`） |
| 代码量 | `Source/Core` 约 5.2 万行，`Source/UI` 约 6.5 万行（.h + .cpp） |
| 许可证 | GPLv3 |

---

### 2. 窗口（UI 层）扫描结果

#### 2.1 窗口层级

```
MainWindow（Core/App.cpp，DocumentWindow，最小 1024×650，可选 OpenGL）
└── MainLayout（UI/MainLayout.cpp，组件 ID "MainLayout"）
    ├── Headline              顶部面包屑导航（UI/Headline/）
    ├── TooltipContainer      非模态提示
    ├── InitScreen            启动遮罩；它第一次显示后才调用 Workspace::init()
    └── currentContent        当前页面，同一时间只显示一个：
        ├── Dashboard               工程列表（UI/Pages/Dashboard）
        ├── ProjectPage             工程信息（UI/Pages/Project）
        ├── SequencerLayout         编辑页（UI/Sequencer/SequencerLayout.cpp，ID "SequencerLayout"）
        │   ├── SequencerSidebarLeft    切换卷帘、缩放、跳转、小地图、音量面板、脚本编辑器
        │   ├── PianoRoll（ID "PianoRoll"）    单轨钢琴卷帘，在 pianoViewport 里
        │   ├── PatternRoll（ID "PatternRoll"）编排视图，在 patternViewport 里
        │   ├── ProjectMapsScroller / EditorPanelsScroller  底部小地图、力度和自动化编辑器
        │   └── SequencerSidebarRight   编辑模式、撤销重做、和弦工具、琶音、移调、删除
        ├── VersionControlEditor    版本控制（UI/Pages/VCS）
        ├── OrchestraPitPage        乐器和插件（UI/Pages/Instruments）
        └── SettingsPage            设置（UI/Pages/Settings）
```

弹出层：
- **对话框**（UI/Dialogs）：TempoDialog、KeySignatureDialog、TimeSignatureDialog、AnnotationDialog、TrackPropertiesDialog、RenderDialog、ModalDialogInput、ModalDialogConfirmation
- **浮层**（UI/Popups）：CommandPalette、ScriptingPlayground、ChordPreviewTool、ArpPreviewTool、RescalePreviewTool、ModalCallout
- **菜单**（UI/Menus）：ProjectMenu、ClipMenu、各种选区菜单

#### 2.2 页面切换和导航

- 树结构：RootNode → ProjectNode → PianoTrackNode / AutomationTrackNode / PatternEditorNode / VersionControlNode。另外还有 SettingsNode 和 OrchestraPitNode。
- 切换页面：`TreeNode::setSelected()` → 节点的 `showPage()` → `MainLayout::showPage(page, node)`。
- 钢琴卷帘：`PianoTrackNode::showPage()` → `ProjectNode::showLinearEditor(clip)`，钢琴卷帘显示这条轨道的这个 clip。
- `ProjectNode::setEditableScope(clip, focus)`（ProjectNode.cpp 273 行）：切换钢琴卷帘的可编辑范围，并广播 `onChangeViewEditableScope`。
- `ProjectNode::showPatternEditor()`（291 行）：切到编排视图。
- 命令方式：`SwitchToEditMode`、`SwitchToArrangeMode`、`SwitchToVersioningMode`（在 `MainLayout::handleCommandMessage` 里处理）。
- **注意**：`MainLayout::showPage()` 一开始就调用 `App::dismissAllModalComponents()`，所以切页面会关掉所有弹窗。

#### 2.3 命令系统（让 AI "按快捷键"的入口）

- **命令表**：`UI/Common/CommandIDs.h` 定义了约 250 个命令 ID，包括移调、量化、连奏、播放、缩放、撤销、切换视图等。`CommandIDs::getIdForName("TransposeUp")`（CommandIDs.cpp 25 行）可以按名字查 ID。
- **快捷键流程**：`MainLayout::keyPressed` → `HotkeyScheme::dispatchKeyPress`（HotkeyScheme.cpp 220 行）→ 按 `Resources/hotkeySchemes.json` 里的 `receiver` 找到对应组件（组件 ID 见 `UI/Common/ComponentIDs.h`）→ `postCommandMessage(commandId)`。这一步是**异步**的。
- **广播**：`MainLayout::broadcastCommandMessage(id)` 把命令发给所有可见、启用、并且有组件 ID 的组件。工具栏按钮和命令面板都走这条路。遍历时会跳过子组件数不少于 16 的组件的子节点。
- **可用性判断**：`RollBase::canHandleCommand(id)`。例如 PatternRoll 的很多命令要求正好选中 1 个 clip（PatternRoll.cpp 837 行起）。
- **列出可用命令**：`CommandPaletteCommonActions::getActions()` 会列出当前可见组件上绑了快捷键、并且此刻可用的命令，以及它们的本地化名称。这段逻辑可以直接拿来给 AI 生成"当前可用操作列表"。

各组件处理哪些命令：

| 组件 | 处理的命令 |
|---|---|
| MainLayout | 切换页面和模式、命令面板、脚本编辑器、前进/后退 |
| SequencerLayout（580 行起） | 导入/导出 MIDI、渲染 WAV/FLAC/OGG、切换两种卷帘 |
| RollBase（1368 行起，两种卷帘共用） | 编辑模式、撤销重做、缩放、时间轴跳转、播放/录音/停止、加调号/拍号/标注、整体改速度、节拍器 |
| PianoRoll（1473 行起） | 光标移动和选择、全选、复制/剪切/粘贴/删除、移调（半音/调内/八度/五度）、改长度、断奏/连奏/合并、去重叠、旋律倒影、逆行、和弦转位、力度、连音、量化、循环选区、和弦工具、琶音、重配音阶、轨道删除/复制/重命名 |
| PatternRoll（907 行起） | clip 的删除、静音/独奏、移调、音量、平移、量化、逆行、新建轨道菜单、分组方式 |

#### 2.4 卷帘的可编程接口

| 接口 | 作用 | 备注 |
|---|---|---|
| `RollBase::zoomToArea(minBeat, maxBeat)`（RollBase.cpp 482 行） | 缩放到指定拍范围 | 立即生效，没有动画；缩放被锁定时只滚动；超出卷帘范围会触发断言 |
| `PianoRoll::zoomToArea(minKey, maxKey, minBeat, maxBeat)`（PianoRoll.cpp 499 行） | 同时缩放音高范围 | |
| `PianoRoll::selectEvents(Array<Note>, deselectOthers)` | 选中指定音符，界面高亮 | 只能选当前可编辑 clip 里的音符 |
| `selectEventsInRange()`、`selectAll()`、`deselectAll()` | 按范围选、全选、取消 | |
| `PianoRoll::addNewNote(key, beat)` | 等同于用画笔点一下，一次一个音 | |
| `PianoRoll::getLassoOrEntireSequence()` | 命令的作用对象：有选区就是选区，否则是整条轨道 | |
| `RollBase::startFollowingPlayhead()`、`scrollToPlayheadPositionIfNeeded()` | 视图跟随播放头 | |
| `PianoRollCursor`（命令 `CursorMove*`、`CursorInteract`） | 键盘光标 | 可以拿来当"AI 光标"，显示它在哪里操作 |
| `PatternRoll::selectClip(clip)`、`addNewClip(row, beat)` | 编排视图里选中或新建 clip | |
| `ProjectNode::getLastFocusedRoll()` | 拿到当前显示的卷帘 | 内部调用 `SequencerLayout::getRoll()` |

#### 2.5 数据和编辑入口

- **单位**：1 beat = 1 个四分音符；`ticksPerBeat = 16`，最短音符是 1/64 拍（`Source/Common.h` 160–170 行）。力度是 0–1 的浮点数。拍号可以在时间轴上变化，也可以按轨道单独设置，所以"第几小节"要按拍号换算。
- **音符**：`Note(sequence, key, beat, length, velocity)`。修改时用 `withKey/withBeat/withLength/...` 生成新对象，再调用 `change`。
- **批量修改**：`PianoSequence::insertGroup / removeGroup / changeGroup(..., undoable)`，可撤销。
- **音乐操作**：`SequencerOperations`（UI/Sequencer/Helpers，2708 行）有几十个操作，大多带 `undoable` 和 `shouldCheckpoint` 参数。`PatternOperations`（991 行）是 clip 级操作。
- **建轨道**：`SequencerOperations::createPianoTrackTemplate(...)` + `UndoStack::perform(new PianoTrackInsertAction(...))`，参考 ProjectMenu.cpp 424–440 行。
- **新建/打开工程**：`RootNode::addEmptyProject(file, template)` 和 `RootNode::openProject(file)` 都不经过文件选择框。
- **撤销**：`ProjectNode::checkpoint()` 开一个新事务；`UndoStack` 提供 `beginNewTransaction / undo / redo`。
- **版本控制**：`VersionControl::commit(items, message)`，可以在每轮 AI 操作前留一个快照。
- **播放**：`Transport::startPlaybackFragment(start, end, looped)`、`seekToBeat`、`stopPlayback`、`previewKey`。
- **和弦名解析**：`ChordCompiler` 能解析 `Am7/G`、`sus 4`、`add 9`、转位等写法，但它是 `CommandPaletteChordConstructor.cpp` 里的私有类（1181 行），要复用得先抽出来。

#### 2.6 弹窗和模态（最需要注意的地方）

- 下面这些命令会弹出模态框等用户输入：
  - **轨道属性**：RenameTrack（TrackPropertiesDialog）、SetTrackTimeSignature
  - **速度**：ProjectSetOneTempo、TrackSetOneTempo（TempoDialog）
  - **时间轴**：AddKeySignature、CursorEditHarmonicContext（KeySignatureDialog），AddTimeSignature，AddAnnotation
  - **其他**：CreateArpeggiatorFromSelection、ShowNewTrackPanel、渲染、导入/导出 MIDI（系统文件框）、新建工程（系统文件框）
- `App::showModalComponent()` 会先关掉已有的模态组件。
- **输入被挡住**：模态组件打开时，JUCE 会挡住同一进程里其他组件的鼠标和键盘输入。Helio 的弹窗在别处被点击时会自己关掉：`DialogBase::inputAttemptWhenModal()` 直接执行取消，CommandPalette、ModalCallout、ScriptingPlayground 也会关闭。所以如果聊天框放在 Helio 进程里，弹窗打开时没法在聊天框里输入，点一下聊天框还会关掉弹窗。
- 有模态组件时，`MainLayout::keyPressed` 直接返回，快捷键不生效。
- 脚本编辑器 ScriptingPlayground 也是模态的。
- **结论**：AI 的操作路径要绕开这些弹窗，直接调用弹窗点"确定"后执行的那段逻辑。例如改速度直接调 `SequencerOperations::setOneTempoForProject()`。

#### 2.7 现有的反馈组件

- `MainLayout::showTooltip(text, icon)`：非模态提示，20 秒后自动隐藏。可以用来显示"AI：正在添加贝斯…"。
- SuccessTooltip / FailTooltip：对勾和叉号动画。
- `SequencerOperations::previewSelection()`：播放一下选中的音。移调命令改完就会调用它。

#### 2.8 脚本引擎

- `Core/Scripting` 里是一门 Lisp 风格的小语言，内置函数有：
  - **轨道**：`track:make`、`track:add-notes`
  - **音阶**：`scale:find`、`scale:render-key`
  - **时间轴和工程**：`timeline:add-key`、`timeline:reset`、`project:reset`
  - **变换**：`refactor:arpeggiate / quantize / legato / staccato / retrograde / invert-melody / invert-chord / transpose-in-scale / cleanup-overlaps / align-to-scale / join-adjacent`

  完整列表见 ScriptEngine.cpp 904 行起。
- 脚本改工程要通过 `ScriptEngine::SideEffects` 接口。目前只有模态的 ScriptingPlayground 实现了它（ScriptingPlayground.cpp 1232 行起）。给 AI 用的话，要另写一个不依赖弹窗的实现。
- 上游在 Muzik 之后又改了几轮脚本，所以建议先合并上游。

#### 2.9 布局空间和生命周期

- **布局**：`MainLayout::resized()` 只做两件事：顶部放 headline（使用原生标题栏时），其余空间全给 currentContent。要加常驻聊天面板，就在这里从右侧切一块，同时改 `getBoundsForPopups()`。
- **宽度**：SequencerLayout 左右两条侧栏各约 38px，窗口最小宽 1024px。如果再放一个 360px 宽的聊天面板，卷帘只剩约 590px，所以面板要能收起，或者调大最小宽度。
- **组件重建**：`App::recreateLayout()`（在设置里切换语言、字体、主题时触发）会重建 MainLayout，并通过 `recreateSubtreePages()` 重建所有页面和卷帘。所以聊天记录不能存在面板组件里，AI 模块也不能长期持有卷帘指针，每次用时都要重新获取。
- **焦点**：`MainLayout::restoreLastOpenedPage()` 和切页面都会抢键盘焦点。如果聊天框在 Helio 里，AI 操作完要把焦点还给输入框。
- **启动时机**：Workspace 在 InitScreen 第一次显示后才初始化。AI 服务要等 `App::isWorkspaceInitialized()` 为真以后再接受请求。

#### 2.10 Mac 构建现状

- **Xcode 工程**：`Projects/macOS/Helio.xcodeproj` 已经存在。设置是 C++17，最低 macOS 10.13，架构包含 arm64。
- **签名**：签名身份是作者的 "Developer ID Application"，要换成自己的证书。开发期可以用 "Sign to Run Locally"。
- **权限**：开了 Hardened Runtime，没有开 App Sandbox（`App.entitlements` 只有 disable-library-validation 和 audio-input）。所以监听本机端口、启动子进程都不用额外申请权限。
- **更正**：上一轮我说 jucer 里 macOS 配置写的是 c++11，可能要改。实际生成好的 Xcode 工程已经是 C++17，只有用 Projucer 重新生成工程时才需要注意这一点。
- **新文件**：新加的源文件要登记到 `Projects/Projucer/Helio.jucer`，再重新生成各平台工程。macOS 开了 unity build，所以新文件里的静态函数和匿名命名空间不能和其他文件重名。
- **网页组件**：`JUCE_WEB_BROWSER=0`，而且 JUCE 7.0.2 的 WebBrowserComponent 没有 JS 和 C++ 互相调用的接口（`evaluateJavascript` 这类接口不在这个版本里）。所以在 Helio 内部用网页做聊天界面不划算。
- **子进程**：JUCE 的 `ChildProcess` 只能读子进程输出，不能写它的 stdin。所以 Helio 和外部进程通信要走本机 socket。

---

## 第二部分　总体设计

### 0. 已确定的决策

| # | 决策 | 对设计的影响 |
|---|---|---|
| 1 | AI 面板嵌在 Helio 窗口里，交互参照 coding agent | 用 JUCE 原生组件实现，挂在 MainLayout 右侧 |
| 2 | 模型、API key 等设置放在面板自己的设置页 | 面板有两个视图：对话和设置 |
| 3 | Agent 循环自己写 | 用 C++ 实现，跑在 Helio 进程里，不需要外部进程和 socket |
| 4 | 越快越好 | 不加任何演示停顿；默认不自动试听；尽量减少和模型之间的往返 |
| 5 | 合并上游、对外分发先不管 | 设计不依赖上游的新提交，也不妨碍以后签名分发 |

**关于第 3 条**：上一版计划把 Agent 放在外部 Python 进程里，主要是为了避开模态弹窗，也方便用网页写聊天界面。现在界面嵌进 Helio、用 JUCE 原生组件写，外部进程就没必要了。放在进程内有三个好处：
- 只有一个程序，不用打包 Python；
- 不用设计进程间协议；
- 工具直接调 C++ 接口。

代价是 HTTP 流式读取和 JSON 处理要用 JUCE 来写，做法见 4.3 节。

---

### 1. 范围

**第一版包含**
- 面板：对话视图（消息、工具卡片、计划卡片、确认卡片、错误卡片）、输入框、设置视图
- 自研 Agent 循环：流式输出、多轮工具调用、停止、重试
- 模型服务：Anthropic Messages API 和 OpenAI 兼容的 Chat Completions，两种协议都做成可替换的适配层
- 工具：读工程、读音符、建/删/改轨道、增删改音符、音符变换、速度、调号、拍号、段落标记、复制小节、播放/停止、更新计划
- 视图跟随：AI 改哪里，界面就切到哪里，并选中改动的结果
- 导出音频给 Agent：把指定小节渲染成音频。模型支持音频输入时，把音频附进下一次请求；不支持时只返回本地算出的音频统计（见 5.7）
- 撤销本轮
- API key 存在 macOS 钥匙串里

**第一版不包含**
- 无头模式；Windows/Linux 适配（代码不刻意排除，但只在 Mac 上验证）
- 自动化轨道（音量、声像等 CC 曲线）的编辑
- 按轨道单独设置的拍号
- 脚本工具 `run_script` 和和弦名解析工具（放到 M4）
- 多个工程同时跑 Agent

---

### 2. 总体架构

```
MainLayout
├── Headline                 新增 AI 按钮
├── currentContent           现有页面，宽度让给面板一部分
└── AgentPanel               新增（Source/UI/Agent/）
    ├── AgentPanelHeader
    ├── AgentConversationView ⇄ AgentSettingsView
    └── AgentComposer
             │ 读写（消息线程）
             ▼
App::Agent() → AgentService  新增（Source/Core/Agent/），由 App 持有，界面重建时不受影响
├── AgentSettings      非敏感设置存 Config，API key 存钥匙串
├── AgentSession       每个工程一个会话：消息历史 + 时间线条目
├── AgentWorker        后台线程：跑 Agent 循环、发 HTTP 请求
├── LlmProvider        AnthropicProvider / OpenAICompatibleProvider
├── ContextBuilder     工程摘要、状态头、记谱换算
├── ToolRegistry       工具定义：名称、说明、JSON schema、处理函数
├── ChangeRecorder     记录工具改了什么（ProjectListener）
├── VisualDriver       视图跟随
├── AudioExporter      渲染指定小节、转成适合上传的格式、计算音频统计
└── TurnManager        一轮一个撤销事务；撤销本轮
             │ 工具在消息线程执行
             ▼
ProjectNode / PianoSequence / SequencerOperations / Transport（现有）
             │ ProjectListener 广播
             ▼
PianoRoll / PatternRoll 自动刷新（现有，不用改）
```

| 模块 | 职责 | 运行线程 |
|---|---|---|
| AgentPanel 及子组件 | 显示会话、收集输入、编辑设置；本身不保存状态 | 消息线程 |
| AgentService | 总入口：找到当前工程的会话、启动和停止一轮、管理设置 | 消息线程 |
| AgentSession | 一个工程的消息历史（发给模型的）和时间线条目（给界面的），变化时通知界面 | 消息线程读写 |
| AgentWorker | 一轮的循环：组装请求 → 流式读取 → 分发工具 → 再请求 | 后台线程 |
| LlmProvider | 把内部消息格式转换成各家 API 的格式，解析流式响应 | 后台线程 |
| ContextBuilder | 生成状态头和 `get_project` 结果；负责小节:拍、音名和内部 beat、key 之间的换算 | 消息线程 |
| ToolRegistry | 注册工具、生成工具定义、校验参数、执行工具 | 消息线程 |
| ChangeRecorder | 工具执行期间监听 ProjectListener，汇总增删改，供工具结果和视图跟随使用 | 消息线程 |
| VisualDriver | 按改动切轨道、缩放、选中 | 消息线程 |
| AudioExporter | 在消息线程上启动渲染；之后的等待、转码和统计在 worker 线程上做（见 5.7） | 两者都有 |
| TurnManager | 每轮开一个带专用 id 的撤销事务，结束时合并成一个 | 消息线程 |

---

### 3. 界面设计

草图见 `helio-ai-agent-mock.svg`。

#### 3.1 位置和布局

- **挂载位置**：面板挂在 `MainLayout` 上，不放在 SequencerLayout 里。这样工程列表、编排、版本控制等所有页面都能用，切页面时面板不动。
- **布局计算**：在 `MainLayout::resized()` 里先从右侧切出面板宽度，剩下的再给 headline 和 currentContent。同时修改 `getBoundsForPopups()`，让弹窗不盖住面板。
- **宽度**：默认 400px，可以拖动面板左边缘调整，范围 320–560px，并且不超过窗口宽度的 45%。
- **开关方式**：
  - Headline 右侧新增 AI 按钮。使用自定义标题栏时，现有的命令面板按钮是隐藏的，AI 按钮要一直显示。
  - 快捷键 ⌘L。在 Mac 上没被占用；Ctrl+L 在卷帘里是"向右平移"，两者不冲突。
  - 命令面板里的"切换 AI 面板"。
- **记忆**：面板宽度和开关状态存到 Config，下次启动时恢复。
- **新命令**：`CommandIDs` 新增 `ToggleAgentPanel`、`FocusAgentInput`、`AgentStop`，同时在 `CommandIDs.cpp` 里登记名字，在 `hotkeySchemes.json` 的 MainLayout 下绑定快捷键。

#### 3.2 面板结构

1. **头部**：标题、当前模型名、新对话、会话历史（M3）、设置、收起。
2. **对话区**：时间线，条目从上往下排。流式输出时自动滚到底部；用户往上翻过就不再自动滚，改为显示"回到最新"按钮。
3. **输入区**：上下文标签、输入框、发送/停止按钮、状态行（运行状态、token 用量）。

#### 3.3 时间线条目

| 条目 | 内容 | 交互 |
|---|---|---|
| 用户消息 | 文本，以及发送时附带的上下文标签 | 复制；编辑后重发（M3） |
| AI 文本 | 流式显示的轻量 Markdown：段落、粗体、行内代码、列表、代码块 | 复制 |
| 工具卡片 | 图标 + 操作名 + 一句话结果，例如"添加音符 · Piano · +32 音 · 1–8 小节"；状态有进行中、完成、失败、已取消 | 点击后定位到改动位置；可展开查看参数和原始结果 |
| 计划卡片 | AI 通过 `update_plan` 写的待办列表，每项带状态 | 只读 |
| 确认卡片 | 删除类操作前的确认 | 允许 / 拒绝 / 本会话都允许 |
| 错误卡片 | 网络错误、鉴权失败、额度用完等 | 重试；鉴权失败时多一个"打开设置" |
| 本轮结尾 | 耗时、操作数、token 用量 | 撤销本轮（见 5.5）；"让 AI 听这一段"（渲染本轮改过的小节，发给模型评价，见 5.7） |
| 音频卡片 | `render_audio` 的结果：小节范围、时长、文件大小、是否已发给模型、音频统计 | 播放这段渲染结果；在 Finder 里显示文件 |

Markdown 用 `AttributedString` + `TextLayout` 渲染，代码块用等宽字体。JUCE 的 TextLayout 不支持鼠标选中文字，所以 v1 每条消息提供"复制"按钮。

#### 3.4 输入框

- **按键**：
  - Enter 发送，Shift+Enter 换行。
  - Esc：正在运行时停止；没在运行时把焦点交还给编辑区。
  - ↑：输入框为空时调出上一条消息。
- **运行中**：可以继续打字，但发送按钮变成停止按钮。v1 不做消息排队。
- **斜杠命令**：
  - `/new` 新对话
  - `/undo` 撤销本轮
  - `/settings` 打开设置
  - `/model <名字>` 临时换模型
- **上下文标签**：工程名、当前轨道、选区（例如"选中 12 音 · 5–8 小节"）。选区标签可以点 × 去掉，这一条消息就不附带选区。
- **高度**：根据内容在 1 到 8 行之间自动变化。
- **实现**：输入框是 `TextEditor` 的子类，参照 `CommandPaletteTextEditor` 和 `DialogTextEditor`，自己处理 Enter 和 Esc。

#### 3.5 设置视图

点头部的 ⚙ 进入，替换掉对话区；点左上角"返回"回到对话。

| 分组 | 字段 | 默认值 | 存储位置 |
|---|---|---|---|
| 模型服务 | 服务商：Anthropic / OpenAI 兼容 | 待定（见第 10 节） | Config |
| | Base URL | 按服务商填官方地址；可以改成公司网关或代理 | Config |
| | API Key | 空；输入框里打码显示 | 钥匙串 |
| | 模型 | 空，必须填写；下拉列表放常用名字，也可以手填 | Config |
| | 测试连接 | 发一个很小的请求，显示是否成功和耗时 | — |
| 生成 | 最大输出 tokens | 8192 | Config |
| | 温度 | 不传，用服务商的默认值 | Config |
| | 请求超时 | 60 秒 | Config |
| 行为 | 视图跟随 AI 操作 | 开 | Config |
| | 改完自动试听 | 关 | Config |
| | 删除前确认 | 开 | Config |
| | 调试日志（记录请求和响应，不包含 key） | 关 | Config |
| 音频 | 模型支持音频输入 | 关；打开后 `render_audio` 才会把音频附进请求 | Config |
| | 上传格式 | WAV（兼容性最好）；可选 FLAC、OGG | Config |
| | 采样率 / 声道 | 16 kHz / 单声道 | Config |
| | 单次最长 | 30 秒；超过就只渲染前 30 秒并告诉模型 | Config |
| 自定义指令 | 多行文本，追加到系统提示词后面 | 空 | Config |
| 用量 | 本会话的输入和输出 tokens | — | 内存 |

- **非敏感设置**：通过 `App::Config().setProperty()` 保存，键名加到 `SerializationKeys.h` 的 `Serialization::Config` 里。
- **API key**：不进 Config，因为 Config 是明文文件 `settings.helio`。

#### 3.6 键盘和焦点

- **⌘L**：
  - 面板关着：打开面板并聚焦输入框；
  - 面板开着、焦点不在输入框：聚焦输入框；
  - 焦点已经在输入框：收起面板。
- **快捷键冲突**：焦点在输入框时，普通按键由输入框处理，不会触发编辑区的快捷键。输入框不处理的组合键（比如 ⌘P）会继续传给 MainLayout，照常生效。
- **⌘Z**：在输入框里是撤销文字。撤销 AI 的修改可以用"撤销本轮"按钮、`/undo`，或者先点一下编辑区再按 ⌘Z。因为整轮合并成一个撤销事务（见 5.5），在编辑区按一次 ⌘Z 就能撤掉整轮。
- **焦点归还**：AI 切换页面时，`MainLayout::showPage()` 会抢走键盘焦点。如果发送消息时焦点在输入框，每个工具执行完都要把焦点还给输入框。

#### 3.7 和现有界面的关系

- **模态弹窗**：面板和 Helio 在同一个进程里。用户自己打开弹窗时，面板也收不到输入，这和 Helio 的其他部分一样。AI 的工具从不打开弹窗。AI 切换页面时会关掉用户打开的弹窗，这是 `showPage()` 现有的行为。
- **界面重建**：`App::recreateLayout()`（切换语言、字体、主题时触发）会重建 MainLayout 和面板。所有状态都放在 AgentService 里，面板重建后重新绑定即可，正在跑的一轮不受影响。
- **主题**：
  - 颜色用 `ColourIDs`，字体用 `Globals::UI::Fonts`。
  - 图标优先复用 `Icons` 里已有的：settings、console、play、stop、undo、copy、close、apply、fail、list、expand、back、forward、progressIndicator。
  - 缺"发送"图标，可以先用 forward 代替。

---

### 4. Agent 运行时

#### 4.1 线程模型

- **消息线程**：所有界面操作、所有工具执行、会话数据的修改都在这里。
- **AgentWorker 线程**：同一时间只跑一轮，负责组装请求、HTTP 流式读取、解析响应、调度工具。
- **工具调度**：
  - worker 用 `MessageManager::callAsync` 把工具投递到消息线程，再用 `WaitableEvent` 等结果。
  - 等待期间每 100ms 检查一次是否被要求停止。
- **界面更新**：worker 收到的文本增量先放进缓冲区，最多每 33ms 通过 `AsyncUpdater` 通知一次界面，避免逐字重绘。
- **退出**：`App::shutdown()` 在销毁窗口之前先停掉 AgentService：取消 HTTP 请求，通知线程退出，等它结束。否则可能出现 worker 还在等消息线程、消息线程却已经开始销毁对象的情况。

#### 4.2 一轮的流程

```
用户发送
 → [消息线程] TurnManager.begin：开撤销事务（专用 id），截取选区和视图快照
 → [消息线程] ContextBuilder 生成状态头，和用户文字合成本轮第一条消息
 → [worker]   请求模型（流式）
               ├─ 文本增量 → 时间线上的"AI 文本"
               └─ 工具调用（可能有多个）→ 时间线上的"工具卡片"（进行中）
 → 有工具调用？
     是 → [消息线程] 逐个执行：校验参数 → 执行 → ChangeRecorder 汇总 → VisualDriver 跟随
          → 结果写回卡片，并作为 tool_result 加入历史 → 回到"请求模型"
     否 → 本轮结束
 → [消息线程] TurnManager.end：合并本轮的撤销事务，显示本轮结尾条目
```

- **上限**：每轮最多 30 次模型请求、200 次工具调用。超过就停下，并在时间线上说明原因。
- **停止**：取消 HTTP 请求；还没执行的工具标为"已取消"；已经执行的修改保留，可以用"撤销本轮"撤掉。

#### 4.3 模型服务适配

- **内部消息格式**：统一用"角色 + 内容块"。内容块有四种：文本、工具调用 `{id, name, input}`、工具结果 `{id, content, is_error}`、音频 `{mime, base64}`。每个适配器负责和自家格式互相转换。
- **能力标记**：每个适配器声明自己是否支持音频输入、接受哪些音频格式。不支持时，音频块不会发出去（见 5.7）。
- **AnthropicProvider**：
  - 请求：`POST {base}/v1/messages`，头部带 `x-api-key` 和 `anthropic-version`，设置 `stream: true`。
  - 解析：按 SSE 事件分别取文本增量和工具参数增量。工具参数是分段到达的 JSON 字符串，要拼完整再解析。
  - 缓存：系统提示词和工具定义加缓存标记，减少重复输入的耗时和费用。
- **OpenAICompatibleProvider**：
  - 请求：`POST {base}/chat/completions`，头部带 `Authorization: Bearer`，设置 `stream: true`。
  - 解析：工具调用在 `delta.tool_calls` 里按 index 分段到达。
  - 大多数公司网关和代理都兼容这个格式。
- **字段细节**：以实现时各家的最新文档为准。
- **HTTP**：用 JUCE 的 `URL::withPOSTData()` + `createInputStream()`，通过 `InputStreamOptions` 设置 `withExtraHeaders`、`withStatusCode`、`withConnectionTimeoutMs`。Mac 上底层是 NSURLSession。`Info-App.plist` 里已经有 `NSAllowsArbitraryLoads`，所以 http 地址的网关也能连。
- **流式读取**：
  - JUCE 在 Mac 上的 `WebInputStream::read(buf, n)` 会一直等到凑够 n 个字节或连接结束才返回（`juce_mac_Network.mm` 465 行）。所以要逐字节读、自己切行，读到空行就处理一个 SSE 事件。
  - 不用 `InputStream::readNextLine()`：它在遇到 `\r` 后会尝试回退读取位置，网络流不支持回退。
- **停止**：调用 `WebInputStream::cancel()`。
- **重试**：
  - 429、5xx、连接失败：指数退避重试 3 次（间隔 1s、2s、4s），时间线上显示"重试中"。
  - 401、403：不重试，直接报错，并提示打开设置。

#### 4.4 上下文组装

每次请求按顺序包含：
1. **系统提示词的固定部分**：角色、记谱约定、工具使用规则、回复风格。文本放在 `Resources/agent/system-prompt.md`，编进 BinaryData。开发期可以在配置目录放一个同名文件覆盖它，改提示词不用重新编译。
2. **用户的自定义指令**（来自设置页）。
3. **工具定义**（由 ToolRegistry 生成）。
4. **压缩后的历史消息**。
5. **本轮第一条用户消息**：状态头 + 用户输入的文字。

状态头每轮自动带上，这样每轮都能省掉一次 `get_project` 往返。示例：

```
[Helio 状态]
工程：Demo · 100 BPM · 4/4 · C 大调 · 共 8 小节
轨道：t1 Piano（钢琴，1–8 小节，29 音，C4–A5）；t2 Bass（贝斯，1–8 小节，8 音）
当前：Piano 的钢琴卷帘，可见 1–8 小节
选区：Piano 12 个音，5:1–8:4，C4–G5（n41–n52）
```

**历史压缩**：
- 一轮结束后，把这一轮里 `get_notes` 这类大结果换成一句摘要，例如"[已读取 Piano 5–8 小节 12 个音，内容已省略]"。
- 最多保留最近 20 轮。更早的轮次只保留用户原话和 AI 最后一段总结。
- 状态头只留在最新一轮里。旧轮次的状态头已经过时，全部删掉。
- 音频块只在发出它的那一次请求里保留。之后的请求里把它换成"[5–8 小节的音频，已省略]"，否则每次请求都要重新上传几百 KB。

**系统提示词要点**（完整文本在实现时写）：
- 位置写成"小节:拍"，从 1 开始数；拍 = 四分音符，可以是小数，例如"5:2.5"。
- 音高写成音名加八度，C4 = MIDI 60，和 Helio 界面显示一致。
- 一次工具调用尽量写完一整段（一条轨道的若干小节），不要一个音一个音地加。互不依赖的操作在一次回复里一起发出。
- 用户说"这些""选中的"，指的是状态头里的选区。
- 删除轨道、清空大段内容会触发确认卡片，不用另外口头询问。
- 用用户的语言回复；做完只说结果，保持简短。
- 3 步以上的任务先用 `update_plan` 列出计划，并随进度更新。
- 位置和时值必须是 1/16 拍的整数倍；需要三连音感觉时，说明 Helio 做不到精确三连音，改用相近的节奏。`tuplets` 是同音重复，不是连音。
- 速度范围是 16–240 BPM；设置整体速度会覆盖已有的速度变化。

#### 4.5 速度策略

| 做法 | 效果 |
|---|---|
| 不加任何人为停顿或动画等待 | 工具执行速度只取决于代码本身 |
| 状态头自动带上工程摘要 | 每轮少一次往返 |
| 批量工具：一次调用写一整段，也可以同时写多条轨道 | 往返次数和工具调用数都少 |
| 一次回复里的多个工具调用连续执行，全部完成后再回给模型 | 少等一轮 |
| 系统提示词和工具定义开启缓存（Anthropic） | 首字更快，也更便宜 |
| 工具结果只回一句摘要，不回整段数据 | 输入 token 少 |
| 历史压缩 | 对话变长后不会越来越慢 |
| 文本增量节流重绘，最多每秒 30 次 | 界面不卡 |
| 默认不自动试听 | 不占用播放时间 |
| 设置里可以填更快的模型 | 由用户在速度和质量之间取舍 |

**性能目标**（不含模型耗时）：
- 单次工具执行 < 30ms；
- 100 个音以内的批量插入 < 50ms；
- 从收到模型输出到显示在界面上不超过 1 帧。

实现后在调试日志里记录每个工具的耗时，用来验证这些目标。

#### 4.6 错误处理

| 情况 | 处理 |
|---|---|
| 工具参数不合法；轨道或音符 id 找不到 | 返回带 `is_error` 的结果并说明原因，让模型自己修正；卡片标红，但不中断本轮 |
| 参数会触发断言（例如缩放超出卷帘范围） | 执行前先检查范围：能夹到合法范围的就夹，不能的返回错误 |
| 网络失败、超时 | 自动重试；仍失败就显示错误卡片和重试按钮 |
| 鉴权失败 | 错误卡片 + "打开设置" |
| 模型返回的工具参数 JSON 不完整 | 记为工具错误，返回给模型 |
| 运行中用户手动改了工程 | 不锁定编辑。后续工具按 id 校验，找不到就报错，让模型重新读取 |

---

### 5. 工具层

#### 5.1 约定

- **轨道**：`track` 填轨道 id（`t1`）或名称；有重名时必须用 id。
- **位置**：`"小节:拍"`，拍 = 四分音符。换算按时间轴上的拍号（`TimeSignatureEvent::getBarLengthInBeats()`）；没有拍号时按 4/4。
- **时值**：`"1/4"` 这样的分数表示几分音符（1/4 = 1 拍），也可以直接写数字表示拍数。最短是 1/64（Helio 的 `ticksPerBeat = 16`，即每拍 16 格）。**位置和时值都会四舍五入到 1/16 拍**，所以真正的三连音位置表示不出来。Helio 的 tuplet 是"把一个音在时值内同音重复 N 次"，不是乐理上的连音（核对结果见 第四部分 第 0 节）。
- **音高**：音名加八度，C4 = 60。Helio 的 `Temperament` 里中央 C 是 60，界面显示为 C4。v1 只支持十二平均律。
- **力度**：0–1，和 Helio 内部一致。不填时默认 0.5。Helio 画笔的默认力度是 0.25，偏轻。
- **Clip**：
  - Helio 里音符属于轨道，轨道上的每个 clip 都是这段音符的一个实例，所以同一轨道上的多个 clip 会重复同样的音符。
  - v1 默认操作轨道的第一个 clip，位置按这个 clip 的偏移换算成绝对小节。
  - `get_project` 会列出每条轨道有哪些 clip，帮助模型理解哪些段落是重复的。
- **短 id**：音符的内部 id 是 int32（`MidiEvent::Id`），轨道 id 是字符串。对模型统一暴露成短 id（`n41`、`t2`），映射关系保存在会话里。

#### 5.2 工具清单（v1）

每个工具对照源码后的实现规格（具体调用哪个函数、参数怎么换算、撤销和视图、坑）见 第四部分。核对时发现的几处和下表写法不同的地方：
- `create_track` 不能直接用 `createPianoTrackTemplate`，因为它会放一个占位音符；
- `set_tempo` 只能设 16–240 BPM，并且会抹掉已有的速度变化；
- `set_key` 要把 major/minor 映射成 Ionian/Aeolian；
- 力度类变换要由工具自己实现，因为原函数只接受界面选区。

| 工具 | 参数 | 返回 | 类别 | 实现 |
|---|---|---|---|---|
| `get_project` | 无 | 完整摘要：轨道、乐器、clip、速度、调号、拍号、段落标记、长度、可用乐器名、选区、当前视图 | 只读 | ContextBuilder |
| `get_notes` | `track`，`bars`（如 `"5-8"`，可选） | 每行一个音：`id 音名 位置 时值 力度` | 只读 | 读 PianoSequence |
| `create_track` | `name`，`instrument`（可选），`at_bar`（默认 1） | 新轨道 id | 写 | `SequencerOperations::createPianoTrackTemplate` + `PianoTrackInsertAction` |
| `update_track` | `track`，`name`、`instrument`（可选） | 结果摘要 | 写 | `MidiTrack::setTrackName` / `setTrackInstrumentId`（undoable） |
| `delete_track` | `track` | 结果摘要 | 删除，需确认 | `ProjectNode::removeTrack` |
| `add_notes` | `track`，`notes: [{p, t, d, v?}]`，`replace_bars`（可选，先清空这个范围） | 新增数量、范围、音域、新音符 id 区间 | 写 | `PianoSequence::insertGroup`（先 `removeGroup`） |
| `remove_notes` | `track`，`ids` 或 `bars`（加可选的音高范围） | 删除数量 | 删除；超过 64 个音需确认 | `removeGroup` |
| `modify_notes` | `track`，`edits: [{id, p?, t?, d?, v?}]` | 修改数量 | 写 | `changeGroup` |
| `transform_notes` | `track`，`target`（ids / bars / 选区），`op`，`params` | 结果摘要 | 写 | 见下方映射 |
| `set_tempo` | `bpm` | 结果 | 写 | `SequencerOperations::setOneTempoForProject` |
| `set_key` | `bar`，`root`，`scale`（音阶名） | 结果 | 写 | `KeySignaturesSequence::insert`，音阶来自 `Config().getScales()` |
| `set_time_signature` | `bar`，`numerator`，`denominator` | 结果 | 写 | `TimeSignaturesSequence::insert` |
| `add_marker` | `bar`，`text` | 结果 | 写 | `AnnotationsSequence::insert`（段落名，如"主歌""副歌"） |
| `copy_bars` | `tracks`（可选，默认全部），`from`（如 `"1-8"`），`to_bar`，`times`（默认 1） | 复制的音符数 | 写 | 读出范围内的音符，`withNewId` + 平移后 `insertGroup` |
| `play` | `bars`（可选），`loop`（默认否） | 无 | 播放 | `Transport::startPlaybackFragment` |
| `stop` | 无 | 无 | 播放 | `Transport::stopPlayback` |
| `render_audio` | `bars`（可选，默认本轮改过的范围），`reason`（可选，想听什么，例如"贝斯和旋律是否打架"） | 音频统计；如果模型支持音频，下一次请求会附上音频 | 渲染 | AudioExporter，见 5.7 |
| `update_plan` | `items: [{text, status}]` | 无 | 只改界面 | 更新计划卡片 |
| `run_command` | `command`（命令名，必须在白名单里），`target`（见 5.8） | 改动摘要 | 写 | 按目标选中后，调用现有的命令处理代码（见 5.8） |

人能做的所有操作和 AI 的覆盖情况，见 第三部分。

`transform_notes` 的 `op` 对应关系：

| op | 调用 | 说明 |
|---|---|---|
| `transpose` | `SequencerOperations::transposeNotes` | 参数：半音数 |
| `transpose_in_scale` | `shiftInScaleKeyRelative` | 参数：音阶内步数；按时间轴调号 |
| `align_to_scale` | `shiftInScaleKeyRelative`（步数 0） | 吸附到调内音 |
| `quantize` | `quantize` | 参数：格子，1/4、1/8、1/16、1/32 分别传 4、8、16、32 |
| `legato` / `staccato` | `makeLegato` / `makeStaccato` | |
| `retrograde` / `invert_melody` / `invert_chord` | `retrograde` / `melodicInversion` / `invertChord` | |
| `cleanup_overlaps` / `join_adjacent` | `cleanupOverlaps` / `joinAdjacent` | |
| `velocity` | `tuneVolume` / `randomizeVolume` / `fadeOutVolume` | 参数：整体增减、随机幅度、渐弱 |
| `tuplets` | `applyTuplets` | 参数：重复次数 1–9（同音重复，不是连音） |

**传参方式**：这些函数都接受 `NoteListBase`。按 id 或范围挑出的音符要包装成一个新的 `NoteListBase` 实现（暂称 `NoteSubset`），需要实现 `size()`、`getNoteUnchecked()`、`generateTransactionId()`，参照 `Lasso` 和 `PianoSequence` 的写法。调用时一律传 `undoable = true`、`shouldCheckpoint = false`。

**为什么常用操作直接调函数**：`transform_notes` 直接调用底层函数，结果确定、可以带参数（例如移调 +3 半音），也不会触发命令自带的试听。没有单独做成工具的命令，由 `run_command` 补上（见 5.8）。

#### 5.3 执行框架

```cpp
struct AgentToolResult
{
    bool isError = false;
    String summary;          // 返回给模型、显示在卡片上的一句话
    var details;             // 卡片展开后显示的原始结果
};

struct AgentTool
{
    enum class Kind { Read, Write, Destructive, Playback, UiOnly };

    String name;
    String description;      // 给模型看的说明
    var inputSchema;         // JSON schema
    Kind kind;
    std::function<AgentToolResult(const var &input, AgentToolContext &context)> run;
};
```

- **AgentToolContext** 提供：当前 ProjectNode、ContextBuilder（换算）、短 id 映射表、ChangeRecorder、设置。
- **执行顺序**：校验参数（schema 必填项和取值范围）→ 如果是 Destructive 并且需要确认，先等确认 → 挂上 ChangeRecorder → `run` → 摘下 ChangeRecorder → VisualDriver 跟随。
- **ChangeRecorder**：通过 `ProjectNode::addListener` 只在工具执行期间挂上，接收 `onAddMidiEvent`、`onChangeMidiEvent`、`onRemoveMidiEvent`、`onAddTrack`、`onRemoveTrack`、`onChangeTrackProperties` 等事件。汇总出每条轨道的增删改数量、拍范围、音高范围，以及改动音符的列表。这样用户在其他时间做的手动修改不会被算到 AI 头上。

#### 5.4 视图跟随规则

只在"视图跟随 AI 操作"打开时生效。每个写类工具执行完就立即执行，不等待：

| 改动 | 视图动作 |
|---|---|
| 只改了 1 条钢琴轨道的音符 | 切到这条轨道的钢琴卷帘（`setEditableScope(clip, false)`）。改动范围不在可见区域时才调用 `PianoRoll::zoomToArea`。最后 `selectEvents` 选中改动的音符 |
| 改了 2 条或更多轨道 | 切到编排视图（`selectFirstChildOfType<PatternEditorNode>()`）。范围不可见时调用 `RollBase::zoomToArea` |
| 新建轨道 | 切到新轨道的钢琴卷帘 |
| 只改了时间轴（速度、调号、拍号、段落标记） | 不切页面；事件位置不可见时滚动过去 |
| 删除轨道 | 不额外处理（没有钢琴轨道时 Helio 会自己切到编排视图） |
| `play` | 调用 `startFollowingPlayhead()` |

- **范围夹紧**：调用 `zoomToArea` 前，先把范围夹到卷帘的 `getFirstBeat()` / `getLastBeat()` 之内，避免触发断言。
- **焦点**：执行完把键盘焦点还给输入框（见 3.6）。
- **工具卡片的"定位"**：用同一套规则，按卡片里记下的范围和音符重新定位。

#### 5.5 撤销

`UndoStack` 现有两个接口正好可以用：`beginNewTransaction(id)` 可以给事务指定 id；`mergeTransactionsUpTo(id)` 会把这个 id 之后的所有事务合并进这个 id 的事务里（UndoStack.cpp 442 行）。

- **开始**：每轮生成一个专用 id。`UndoActionId` 是 int64，取 `(1 << 40) | 轮次序号`，避开现有 id，也避开 `generateTransactionId` 用"命令 id + 32 位哈希"拼出来的那些 id。然后调用 `project.checkpoint(轮次 id)`。
- **进行中**：所有工具都传 `shouldCheckpoint = false`。万一某个调用内部自己开了新事务也没关系，结束时会合并。
- **结束**：如果本轮有改动，调用 `mergeTransactionsUpTo(轮次 id)`。没有改动就不调用，因为这个函数找不到 id 时会触发断言。
- **结果**：一轮 = 一个撤销事务。在编辑区按一次 ⌘Z 就撤掉整轮。
- **"撤销本轮"按钮**：只有当撤销栈顶的事务 id（`getUndoActionId()`）等于这一轮的 id 时才可以点；否则置灰，并提示"之后还有其他修改"。
- **已知限制**：如果用户在 AI 运行期间手动做了修改，这些修改会被合并进这一轮，撤销本轮时会一起撤掉。界面上会提示这一点。

#### 5.6 确认

- **需要确认的操作**：`delete_track`，以及删除超过 64 个音符的 `remove_notes`。
- **流程**：worker 在 `WaitableEvent` 上等待，直到用户点击，或者用户按了停止。
- **"本会话都允许"**：在当前会话里记住，之后同类操作不再询问。
- **关闭确认**：设置里关掉"删除前确认"后，所有操作都直接执行。

#### 5.7 导出音频给 Agent

**两个入口**
- 模型主动调用工具 `render_audio`。
- 用户点本轮结尾的"让 AI 听这一段"按钮。它会渲染本轮改过的小节，再把"请听这段音频并评价：……"作为下一条消息发出去。

**Helio 现有的渲染能力**（`Transport::startRender` → `RendererThread`，RendererThread.cpp）

| 事实 | 对设计的影响 |
|---|---|
| 渲染范围要么是整个工程，要么是当前的循环区间：开了循环时从循环起点开始，到循环终点之后停止 | 需要能渲染指定范围，又不能改动用户的循环设置。所以给 Transport 加一个 `startRenderRange(target, format, startBeat, endBeat)`：调用 `fillPlaybackContextAt(startBeat)` 生成上下文后，只在这份上下文里设置循环和终点 |
| 渲染在独立线程上离线进行，不按实时速度，用的是 CPU 能跑多快就多快的速度；另外有固定等待：开始前 200ms、写完后 100ms、收尾 300ms | 每次至少要额外花约 0.6 秒，实际速度取决于音源和插件，实现后要实测 |
| 渲染期间会断开所有音频回调（`disconnectAllAudioCallbacks`） | 渲染前先停止播放；渲染时用户听不到声音 |
| 渲染线程会通过 `callFunctionOnMessageThread` 回到消息线程执行 | **不能在消息线程上等渲染结束**，否则会死锁。所以工具在消息线程上只负责启动渲染，等待放到 worker 线程上，每 50ms 查询一次 `isRendering()` |
| 采样率和声道数跟随音频设备，一般是 44.1/48 kHz 立体声；格式支持 WAV、FLAC、OGG，16 位 | 上传前要先转码 |
| 循环模式按"最后一个事件到达终点"判断结束，可能会截掉尾音 | 渲染范围的终点多加 1 拍，实现时验证 |
| 渲染时会写到目标文件，已存在的同名文件会先删掉 | 写到临时目录，每次用新文件名 |
| 没有 MP3 编码器（`JUCE_USE_LAME_AUDIO_FORMAT=0`） | 如果某个模型只接受 MP3，要另外引入编码库，现在不做 |

**流程**

```
[消息线程] 停止播放 → 校验范围（最长 30 秒，超出就截断）→ startRenderRange(临时文件.wav)
[worker]   每 50ms 查一次 isRendering()，卡片上显示进度（getRenderingPercentsComplete）
[worker]   读回 WAV → 混成单声道 → 重采样到 16 kHz（LagrangeInterpolator）→ 按设置写成 WAV/FLAC/OGG
[worker]   计算音频统计
[消息线程] 更新音频卡片
[worker]   生成工具结果：
             - 统计文字（不管模型能不能听，都会返回）
             - 如果模型支持音频：在 tool_result 之后追加一条用户消息，内容是音频块加一句说明
               （"这是 5–8 小节的渲染音频，请结合 reason 评价"）
```

**为什么音频放在追加的用户消息里**：有的接口（比如 OpenAI 兼容的 Chat Completions）的工具结果只能是文本，所以统一的做法是把音频作为紧跟在工具结果后面的一条用户消息发出去。各家具体放在哪个字段、接受哪些格式，以实现时的文档为准，差异在各自的适配器里处理。

**音频统计**（本地计算，耗时可以忽略）
- 时长、峰值 dBFS、削波的采样点数
- 每小节的响度（RMS）和静音小节，例如"第 7 小节几乎没有声音"
- 各轨道的音量是否失衡：这需要按轨道分别渲染，放到 v2

模型听不了音频时，这些统计也能让它发现"太小声""削波""某一小节是空的"这类问题。

**大小估算**：16 kHz、单声道、16 位的 WAV 每秒约 32 KB。8 小节、100 BPM 约 19 秒，约 0.6 MB，base64 编码后约 0.8 MB。用 FLAC 能小一半左右，但不是所有模型都接受。

**限制和安全**
- 每轮最多渲染 3 次，避免模型反复"听"拖慢速度。
- 同一时间只能有一个渲染任务。用户自己在渲染对话框里导出时，`render_audio` 返回"正忙"。
- 渲染出的音频会发给外部模型服务。设置里的"模型支持音频输入"默认关闭，由用户自己打开。
- 临时音频文件在会话关闭或 Helio 退出时删除。Helio 退出时本来就会删除它的临时目录（`App::shutdown()`）。

#### 5.8 通用命令工具 `run_command`

**目的**：不改现有代码，让 AI 能执行现成的、不弹窗的命令，行为和用户按快捷键完全一样。逐项清单见 第三部分 第 1、2 节。

**参数**

```
run_command {
  command: "ClipTransposeOctaveUp",           // CommandIDs 里的名字，用 CommandIDs::getIdForName 转成 ID
  target:                                     // 三选一，必须和命令所在的组匹配
    { track, ids? | bars? | all? }            // 音符组：在钢琴卷帘上执行
    { clips: [...] } 或 { tracks: [...], bars? } // clip 组：在编排视图上执行
    {}                                        // 工程组：不需要目标
}
```

**执行步骤**（全部在消息线程上）
1. 查白名单，确认命令名和目标组匹配。
2. 准备视图和选区：
   - **音符组**：`setEditableScope(轨道的 clip, false)`，再用 `PianoRoll::selectEvents` 选中目标音符。目标是 `all` 时也要显式全选，因为有些命令要求必须有选区（例如 `NotesVolumeUp`）。
   - **clip 组**：切到编排视图，逐个选中目标 clip。
   - 无论"视图跟随"开不开，这一步都会切换视图：命令处理代码依赖当前卷帘的可编辑 clip 和选区。
3. 调用 `canHandleCommand(id)`，不可用就返回错误和原因，例如"这个命令要求正好选中 1 个 clip"。
4. 直接、同步地调用卷帘的 `handleCommandMessage(id)`。不走 `broadcastCommandMessage`，这样不会有别的组件重复处理。
5. 少数命令会再异步发出后续命令。例如 PatternRoll 的 `TempoUp1Bpm` 在没选中速度轨道时会改为发出 `ProjectTempoUp1Bpm`。所以执行完先用 `callAsync` 让消息循环跑一轮，再收集 ChangeRecorder 的结果。
6. 撤销：命令内部会自己开新事务（`shouldCheckpoint=true`），本轮结束时 TurnManager 会把它们合并（见 5.5）。

**白名单**（第一版）

| 组 | 命令 |
|---|---|
| 音符（钢琴卷帘） | DeleteEvents、NewTrackFromSelection、DuplicateTrack、TransposeUp/Down、TransposeOctaveUp/Down、TransposeFifthUp/Down、TransposeScaleKeyUp/Down、AlignToScale、MakeStaccato、MakeStaccatissimo、MakeLegato、MakeLegatoOverlapping、JoinAdjacent、CleanupOverlaps、MelodicInversion、Retrograde、InvertChordUp/Down、NotesVolumeUp/Down、NotesVolumeRandom、NotesVolumeFadeOut、Tuplet1–9、QuantizeTo1_1–1_32、ToggleMuteClips、ToggleSoloClips、ToggleMuteModifiers |
| clip（编排视图） | DeleteClips、DuplicateTrack、InstanceToUniqueTrack、ClipTransposeUp/Down、ClipTransposeOctaveUp/Down、ClipTransposeFifthUp/Down、ClipVolumeUp/Down、ToggleMuteClips、ToggleSoloClips、ToggleMuteModifiers、Retrograde、QuantizeTo1_1–1_32、TempoUp1Bpm/Down |
| 工程 | ProjectTempoUp1Bpm/Down |

**不放进白名单的命令**
- 会弹窗、浮层或文件框的命令；
- 步长取决于当前缩放的命令：BeatShiftLeft/Right、LengthIncrease/Decrease；
- 会改动用户剪贴板的命令：Copy/Cut/PasteEvents；
- 界面开关、导航、光标、撤销重做、播放录音（这些另有专门的工具）。

**副作用**：移调和和弦转位命令执行后会顺带试听选中的音（`previewSelection`），这和用户按快捷键时一样。

**给模型的说明**：工具描述里列出白名单，以及每个命令一句话的作用（可以复用 `CommandIDs::getTranslationKeyFor` 拿到的英文名）。

---

### 6. 数据和存储

| 数据 | 位置 | 说明 |
|---|---|---|
| 非敏感设置 | Config（`settings.helio`） | 新增键名放在 `Serialization::Config` |
| API key | macOS 钥匙串，service 用 `fm.helio.agent`（bundle id 是 `fm.helio`） | 新增 `AgentKeychain.mm`，用 Security.framework 的 `SecItemAdd / SecItemCopyMatching / SecItemDelete`。juce_core 默认不链接 Security.framework，要在 `Helio.jucer` 的 XCODE_MAC 导出器里加上 `extraFrameworks="Security"` |
| 开发用的 key | 环境变量 `HELIO_AGENT_API_KEY`（只在 Debug 构建里读） | 开发期用 "Sign to Run Locally" 签名，每次重新编译签名都会变，读钥匙串可能反复弹出授权框 |
| 会话历史 | `DocumentHelpers::getConfigSlot()` 所在目录下的 `agent/<工程id>.json` | M3 实现，每个工程保留最近 20 个会话；v1 先只放内存 |
| 调试日志 | 临时目录下的 `Helio/agent-log/` | 只在设置里打开时才写，API key 打码 |
| 渲染出的音频 | 临时目录下的 `Helio/agent-audio/` | 会话关闭或 Helio 退出时删除 |

---

### 7. 代码组织和改动清单

**新增文件**

| 目录 | 文件 | 内容 |
|---|---|---|
| `Source/Core/Agent/` | `AgentService.h/.cpp` | 总入口 |
| | `AgentSession.h/.cpp` | 会话、消息、时间线条目 |
| | `AgentWorker.h/.cpp` | 后台循环 |
| | `AgentSettings.h/.cpp`、`AgentKeychain.h/.mm` | 设置和钥匙串 |
| | `LlmProvider.h`、`AnthropicProvider.cpp`、`OpenAICompatibleProvider.cpp`、`SseReader.h/.cpp` | 模型服务适配和 SSE 读取 |
| | `ContextBuilder.h/.cpp`、`MusicNotation.h/.cpp` | 状态头、音名和小节换算 |
| | `ToolRegistry.h/.cpp`、`Tools/*.cpp` | 工具定义和实现，按类别分文件 |
| | `NoteSubset.h` | 给 SequencerOperations 用的音符子集 |
| | `ChangeRecorder.h/.cpp`、`TurnManager.h/.cpp`、`VisualDriver.h/.cpp` | 改动记录、撤销、视图跟随 |
| | `AudioExporter.h/.cpp` | 按范围渲染、转码、音频统计 |
| `Source/UI/Agent/` | `AgentPanel.h/.cpp`、`AgentPanelHeader`、`AgentConversationView`、`AgentTimelineItems`（各种条目）、`AgentComposer`、`AgentSettingsView`、`AgentMarkdown` | 界面 |
| `Resources/agent/` | `system-prompt.md` | 系统提示词 |

**修改文件**

| 文件 | 改动 |
|---|---|
| `Core/App.h/.cpp` | 持有 AgentService，增加 `App::Agent()`；Workspace 初始化后创建；`shutdown()` 里最先停止 |
| `Core/Audio/Transport/Transport.h/.cpp` | 增加 `startRenderRange(target, format, startBeat, endBeat)`，不改动用户的循环设置 |
| `UI/MainLayout.h/.cpp` | 挂载 AgentPanel，修改 `resized()` 和 `getBoundsForPopups()`，处理新命令 |
| `UI/Headline/Headline.h/.cpp` | 增加 AI 按钮 |
| `UI/Common/CommandIDs.h/.cpp` | 增加 `ToggleAgentPanel`、`FocusAgentInput`、`AgentStop` |
| `Resources/hotkeySchemes.json` | 绑定 ⌘L 等快捷键 |
| `Core/Serialization/SerializationKeys.h` | 增加设置的键名 |
| `Resources/translations.json` | 新增文案（v1 文案先写中文，见第 10 节） |
| `Projects/Projucer/Helio.jucer` | 登记新文件和资源，加 Security.framework，然后重新生成 Xcode 工程 |
| `UI/Sequencer/PatternRoll/PatternRoll.h/.cpp` | 增加 `selectClips(const Array<Clip>&)`，供 `run_command` 多选 clip |
| `Core/Tree/VersionControlNode.h` | 增加 `getVersionControl()`，供 `vcs_commit` 用 |
| `Core/CommandPalette/CommandPaletteChordConstructor.cpp` | 把 `ChordCompiler` 抽成独立文件，供 `add_chords` 用 |
| `Core/Scripting/ScriptEngine.h/.cpp` | 执行时间上限可设置，或者支持外部停止标记，供 `run_script` 用 |
| `UI/Popups/ScriptingPlayground.cpp` | 把不带占位音符的 `makePianoTrackTemplate` 抽到公共位置，供 `create_track` 和 `run_script` 共用 |

**注意**：macOS 开了 unity build，新文件里的静态函数和匿名命名空间里的名字不能和其他文件重复。

---

### 8. 测试和验证

- **单元测试**：用 JUCE `UnitTest`，分类放在 `UnitTestCategories::helio`，和现有测试一样跑。覆盖这几项：
  - SSE 读取器：分段到达、`\r\n`、多行 data；
  - 两个适配器的请求构造和响应解析，用录下来的响应样本；
  - 音名、小节:拍、时值和内部 beat、key 之间的换算，包括拍号变化的情况；
  - 历史压缩，包括音频块在之后的请求里被替换；
  - 音频转码（混成单声道、重采样）和音频统计，用生成的正弦波和静音片段测。
- **假模型**：`ScriptedProvider` 按脚本文件依次返回预先写好的文本和工具调用，不联网。用来稳定地复现界面流程和测量工具耗时，开发调试也不花钱。
- **手工验收场景**：
  1. 空工程："写 8 小节 C 大调钢琴旋律，速度 100" → 新建轨道、出现音符、速度变成 100、⌘Z 一次全部撤掉。
  2. 选中 5–8 小节："改得活泼点，多用八分音符" → 只改选区，视图停在 5–8 小节，新音符被选中。
  3. "加一条贝斯跟着根音走" → 新建贝斯轨道，视图切到贝斯。
  4. "把 1–8 小节复制到 9–16，副歌升高一个八度" → 跨轨道改动，视图切到编排。
  5. "删掉贝斯" → 出现确认卡片；点拒绝后不删除。
  6. 运行中按 Esc → 立即停止，已完成的改动可以撤销本轮。
  7. API key 填错 → 错误卡片，点"打开设置"能修改。
  8. 运行中切换主题（会触发界面重建）→ 面板重建，这一轮继续跑完。
  9. "让 AI 听这一段" → 只渲染本轮改过的小节；用户原来的循环设置不变；音频卡片可以播放；模型的回复里提到了音频内容。
  10. 渲染 5–8 小节时，检查音频的开头和结尾：不缺第 5 小节的第一个音，最后一个音的尾音没被截掉。
- **听辨实验**（决定"让模型听"值不值得用）：渲染一段 8 小节旋律，故意放 2 个错音和 1 处节奏错误，问模型错在哪个小节。分别用几个支持音频的模型各测几次，记录准确率和耗时。
- **性能**：开启调试日志，检查 4.5 节的目标是否达到。

---

### 9. 里程碑

| 里程碑 | 内容 | 完成标准 | 粗估 |
|---|---|---|---|
| M1 面板和纯聊天 | 面板骨架、开关和宽度、设置视图、钥匙串、一个模型适配器、SSE 流式、停止 | 填好设置后能流式对话，停止有效，切主题不丢状态 | 1 周 |
| M2 工具和跟随 | 工具框架、5.2 节的全部工具（包括 `run_command` 和它的白名单）、ChangeRecorder、VisualDriver、TurnManager、状态头 | 验收场景 1–4、6 通过；白名单里每个命令都至少跑通一次 | 2 周 |
| M3 coding agent 体验和音频 | 工具卡片展开和定位、计划卡片、确认卡片、错误重试、斜杠命令、上下文标签、会话保存和历史；`render_audio`、`startRenderRange`、转码、音频统计、音频卡片、"让 AI 听这一段"、适配器的音频块 | 验收场景 5、7–10 通过；重启后能看到历史会话；完成听辨实验。另外加 `set_loop`、`edit_timeline_event` 两个工具（见第三部分第 16 节） | 1.5 周 |
| M4 扩展 | 第二个模型适配器、`run_script`（不弹窗的 SideEffects）、第三部分第 16 节列出的 M4 工具（编排、修饰器、自动化、切分合并、和声、导入导出、工程信息、版本提交）、提示词调优 | 能完成 16–32 小节小曲的写作和修改，包括编排和速度变化 | 2.5–3 周 |

估算的前提：一个熟悉 C++/JUCE 的人全职做，并且 Mac 构建顺利。合计约 7–7.5 周；M4 变长，是因为加入了第三部分里的新工具。如果只做到 M3，约 4.5 周。

---

### 10. 待决定的问题

1. **先接哪家模型服务**：Anthropic 还是 OpenAI 兼容（例如公司网关）？M1 只实现一个，另一个放到 M4。
2. **默认模型名**：设置里默认留空、让用户自己填，还是预填一个？
3. **面板文案语言**：v1 写死中文，还是一开始就接 Helio 的翻译系统做中英双语？
4. **会话保存**：要不要跨重启保留会话（M3）？还是每次启动从新对话开始？
5. **删除确认**：64 个音的阈值是否合适？
6. **用哪个模型听音频**：你提到的"6.3Astra"我不认识，需要它的文档，确认三件事：同一个请求里能否既带音频又调用工具；接受哪些音频格式和多长的音频；接口是不是 OpenAI 兼容格式。如果它只接受 MP3，就要另外引入编码库。
7. **音频上传**：公司项目的音频能不能发到外部模型服务？

---

## 第三部分　操作清单与 AI 覆盖情况

**怎么扫的**：用脚本扫了源码里的五类东西：
- 所有 `handleCommandMessage` 里的 `case CommandIDs::X` 分支，以及少数用 `if` 判断命令的处理函数；
- `Resources/hotkeySchemes.json` 的快捷键；
- 所有 `MenuItem::item(...)` 菜单项；
- UI 里所有的鼠标处理函数；
- 各个对话框"确定"时执行的代码。

脚本是按正则匹配的，可能漏掉写法特殊的代码，也可能把注释掉的代码算进去（比如 `FollowPlayhead`、`VersionControlStashSelected` 只出现在注释里，已经排除）。每一项在实现工具时还要对照源码再确认一遍。

---

### 0. 结论

- `CommandIDs.h` 里有 251 个命令（不算 `None` 和 `YourNextCommandId` 这两个占位），快捷键表里有 407 条绑定，分布在 12 个接收组件上。
- 和编曲内容直接相关的命令，主要集中在 PianoRoll（音符）、PatternRoll（clip）、RollBase（时间轴、速度、播放）和 ProjectMenu（工程级操作）。其余大部分是导航、光标、菜单和对话框内部的按键，AI 不需要。
- **v1 已覆盖**：音符的增删改和常用变换、轨道的建/删/改、速度、调号、拍号、段落标记、播放。
- **加上 `run_command` 以后**：clip 的移调、音量、静音/独奏、删除、复制轨道、转为独立轨道、连音、量化这些，不用另写工具，v1 就能用。
- **还要新加工具的**：clip 的移动和新建实例、参数化修饰器、自动化轨道、编辑已有的时间轴事件、循环区间、导入导出、切分与合并音符、换到别的轨道、重配音阶、琶音、和弦、工程信息、版本控制提交。这些建议放到 M3/M4，见第 8 节。
- **暂不做**：插件和路由、键位映射、音频设备和界面设置、MIDI 录音、音律转换、删除工程、版本控制的回退和检出。

**覆盖标记的含义**

| 标记 | 含义 |
|---|---|
| 已覆盖 | 第二部分 5.2 节里已有的工具能做到 |
| run_command | 用通用命令工具执行：先按目标选中，再调用现有的命令处理代码（第二部分 5.8 节） |
| 新工具 | 需要新加工具，括号里是建议的工具名和里程碑 |
| 不需要 | 纯界面操作：导航、光标、视图缩放、菜单和对话框内部按键等。AI 有自己的执行路径，不需要模拟这些 |
| 暂不做 | 系统设置、插件、危险操作，或者近期用不上的功能 |

快捷键一栏只列 Mac 上的写法（Command），省略了 Windows/Linux 上对应的 Control 写法。

---

### 1. 音符编辑（PianoRoll）

处理代码：`PianoRoll::handleCommandMessage`（PianoRoll.cpp 1473 行起）。大部分命令作用于选区；带"选区或整轨"的命令，没有选区时作用于整条轨道（`getLassoOrEntireSequence`）。

| 命令 | 快捷键 | 其他入口 | 底层调用 | 弹窗 | AI 覆盖 |
|---|---|---|---|---|---|
| DeleteEvents | X / Delete / Backspace | 选区菜单、右侧栏 | `SequencerOperations::deleteSelection` | 否 | 已覆盖 `remove_notes`；也在 run_command 白名单里 |
| CopyEvents / CutEvents / PasteEvents | ⌘C / ⌘X / ⌘V | 选区菜单、右侧栏 | `copyToClipboard`、`pasteFromClipboard`（粘贴到播放头位置） | 否 | 不需要（会改动用户的剪贴板）；用 `copy_bars` |
| SelectAllEvents | ⌘A | ClipMenu | `selectAll` | 否 | 不需要（工具参数直接指定目标） |
| TransposeUp / TransposeDown | ↑ / ↓ | 右侧栏 | `transposeNotesAndKeys`，并试听 | 否 | 已覆盖 `transform_notes: transpose`；run_command |
| TransposeOctaveUp / Down | ⇧↑ / ⇧↓ | — | `transposeNotes`，并试听 | 否 | 同上 |
| TransposeFifthUp / Down | ⇧⌥↑ / ⇧⌥↓ | — | `transposeNotesAndKeys`，并试听 | 否 | 同上 |
| TransposeScaleKeyUp / Down | ⌥↑ / ⌥↓ | 选区菜单、ClipMenu | `shiftInScaleKeyRelative`（选区或整轨） | 否 | 已覆盖 `transform_notes: transpose_in_scale`；run_command |
| AlignToScale | ⌥A | 选区菜单、ClipMenu | `shiftInScaleKeyRelative`，步数 0 | 否 | 已覆盖 `align_to_scale`；run_command |
| BeatShiftLeft / Right | ← / → | — | `shiftBeatRelative`，步长取决于当前缩放 | 否 | 已覆盖 `modify_notes`（改 t）。步长随缩放变化，不放进 run_command |
| LengthIncrease / Decrease | ⇧→ / ⇧← | — | `shiftLengthRelative`，步长取决于当前缩放 | 否 | 已覆盖 `modify_notes`（改 d）。同上，不放进 run_command |
| MakeStaccato / MakeStaccatissimo | ⌥S / ⇧⌥S | 选区菜单、ClipMenu | `makeStaccato`（选区或整轨） | 否 | 已覆盖 `transform_notes: staccato`；run_command |
| MakeLegato / MakeLegatoOverlapping | ⌥L / — | 选区菜单、ClipMenu | `makeLegato`（选区或整轨） | 否 | 已覆盖 `legato`；run_command |
| JoinAdjacent | ⌥J | 选区菜单、ClipMenu | `joinAdjacent` | 否 | 已覆盖；run_command |
| CleanupOverlaps | ⌥O | 选区菜单、ClipMenu | `cleanupOverlaps` | 否 | 已覆盖；run_command |
| MelodicInversion | ⌥I | 选区菜单、ClipMenu | `melodicInversion` | 否 | 已覆盖 `invert_melody`；run_command |
| Retrograde | ⌥R | 选区菜单、ClipMenu | `retrograde` | 否 | 已覆盖；run_command |
| InvertChordUp / Down | ⌘↑ / ⌘↓ | 选区菜单、ClipMenu | `invertChord`，并试听 | 否 | 已覆盖 `invert_chord`；run_command |
| NotesVolumeUp / Down | = / - | — | `tuneVolume`（需要选区） | 否 | 已覆盖 `transform_notes: velocity`；run_command |
| NotesVolumeRandom / FadeOut | ⌥= / ⌥- | — | `randomizeVolume` / `fadeOutVolume` | 否 | 同上 |
| Tuplet1 – Tuplet9 | ⌥1 – ⌥9 | 选区菜单 | `applyTuplets`：在音符时值内同音重复 N 次，不是乐理上的连音 | 否 | 已覆盖 `tuplets`；run_command |
| QuantizeTo1_1 – 1_32 | — | 选区菜单的子菜单 | `quantize`（选区或整轨） | 否 | 已覆盖 `quantize`；run_command |
| NewTrackFromSelection | ⇧⌘X | 选区菜单 | `createPianoTrack` + `deleteSelection` | 否 | run_command |
| CreateArpeggiatorFromSelection | ⇧A | 选区菜单 | 从选区生成琶音预设，存为用户资源 | 是（起名） | 暂不做 |
| ShowArpeggiatorsPanel | A | 选区菜单、右侧栏 | 琶音浮层（ArpPreviewTool） | 浮层 | 新工具 `arpeggiate`（M4），直接调用 `SequencerOperations::arpeggiate` |
| ShowRescalePanel | R | — | 重配音阶浮层（RescalePreviewTool） | 浮层 | 新工具 `rescale`（M4），调用 `SequencerOperations::rescale` |
| ShowChordPanel | C | 右侧栏；双击卷帘空白处 | 和弦工具浮层（ChordPreviewTool） | 浮层 | 新工具 `add_chords`（M4） |
| ToggleScalesHighlighting / ToggleNoteNameGuides / ToggleShowMidiNumbers | — / G / ⇧G | 左侧栏 | 界面开关（UiFlags） | 否 | 不需要 |
| ToggleVolumePanel | V | 左侧栏 | 界面开关 | 否 | 不需要 |
| SwitchToClipInViewport | F3 | — | 切到视野里的 clip | 否 | 不需要（VisualDriver） |
| ZoomEntireClip | ⌘Tab | 左侧栏 | 缩放到整个 clip | 否 | 不需要 |

### 2. Clip 与编排（PatternRoll）

处理代码：`PatternRoll::handleCommandMessage`（PatternRoll.cpp 907 行起）；可用性判断在 `canHandleCommand`（837 行起），例如很多命令要求正好选中 1 个 clip。

| 命令 | 快捷键 | 其他入口 | 底层调用 | 弹窗 | AI 覆盖 |
|---|---|---|---|---|---|
| DeleteClips | X / Delete / Backspace | 选区菜单、右侧栏 | `PatternOperations::deleteSelection` | 否 | run_command；M4 再加 `remove_clips` |
| ClipTransposeUp / Down | ↑ / ↓ | 选区菜单、右侧栏 | `transposeClips`（±1 半音） | 否 | run_command；M4 再加带参数的 `update_clips` |
| ClipTransposeOctaveUp / Down、FifthUp / Down | ⇧↑ / ⇧↓、⇧⌥↑ / ⇧⌥↓ | — | `transposeClips` | 否 | 同上 |
| ClipVolumeUp / Down | = / - | 右侧栏 | `tuneClips`（±1/32） | 否 | 同上 |
| ToggleMuteClips / ToggleSoloClips | M / S | 选区菜单、ClipMenu | `toggleMuteClips` / `toggleSoloClips` | 否 | run_command；M4 用 `update_clips` 直接设置 |
| ToggleMuteModifiers | ⌥M | ClipMenu | `toggleMuteModifiersStack` | 否 | run_command；修饰器见第 9 节 |
| Retrograde（clip 版） | ⌥R | — | `PatternOperations::retrograde`（至少 2 个 clip） | 否 | run_command |
| QuantizeTo1_1 – 1_32（clip 版） | — | 选区菜单子菜单 | `PatternOperations::quantize` | 否 | run_command |
| DuplicateTrack | F5 | 选区菜单、ClipMenu | 复制轨道（钢琴卷帘里也有这个命令） | 否 | run_command |
| InstanceToUniqueTrack | F6 | 选区菜单 | 把 clip 实例转成独立的新轨道 | 否 | run_command |
| BeatShiftLeft / Right（clip 版） | ← / → | — | `shiftBeatRelative`，步长取决于缩放 | 否 | 新工具 `move_clips`（M4） |
| TempoUp1Bpm / TempoDown1Bpm | ⇧+ / ⇧- | 选区菜单 | 选中速度轨道时调 `shiftTempo`，否则改为发出 ProjectTempoUp/Down | 否 | 已覆盖 `set_tempo`；run_command |
| TrackSetOneTempo | — | 选区菜单 | 给一段范围设成固定速度（`setOneTempoForTrack`） | 是（TempoDialog） | 新工具：`set_tempo` 加 `bars` 参数（M4） |
| RenameTrack | F2 | 选区菜单、ClipMenu | TrackPropertiesDialog（名称、颜色，可多选） | 是 | 已覆盖 `update_track`（M4 加颜色） |
| SetTrackTimeSignature | ⌥F2 | 选区菜单、ClipMenu | 轨道自己的拍号 | 是 | 新工具 `set_track_time_signature`（M4） |
| ShowNewTrackPanel | — | 右侧栏 | 新建轨道菜单 → 选乐器 → 起名 | 浮层 + 弹窗 | 已覆盖 `create_track` |
| ToggleLoopOverSelection | F11 | 选区菜单、右侧栏 | `togglePlaybackLoop` | 否 | 新工具 `set_loop`（M3） |
| PatternsGroupByName / Colour / Instrument / Id | Q / W / E / R | PatternsMenu | 编排视图的分组方式 | 否 | 不需要 |
| SelectAllClips | ⌘A | — | 全选 | 否 | 不需要 |
| ZoomEntireClip | ⌘Tab | 选区菜单 | 打开这个 clip 的钢琴卷帘 | 否 | 不需要 |
| CopyClips / CutClips / PasteClips | — | — | **没有处理代码** | — | 不适用 |

### 3. 轨道

| 操作 | 入口 | 底层调用 | 弹窗 | AI 覆盖 |
|---|---|---|---|---|
| 新建钢琴轨道 | ProjectMenu → 添加轨道 → 选乐器；编排视图的新建轨道菜单 | `createPianoTrackTemplate` + `PianoTrackInsertAction` | 是（起名） | 已覆盖 `create_track` |
| 新建自动化轨道（速度或 CC） | ProjectMenu → 添加自动化 | `createAutoTrackTemplate` + `AutomationTrackInsertAction` | 否 | 新工具 `create_automation_track`（M4） |
| 删除轨道（DeleteTrack） | ClipMenu | `ProjectNode::removeTrack` | 否 | 已覆盖 `delete_track` |
| 重命名、改颜色 | F2；TrackPropertiesDialog | `setTrackName`、`setTrackColour` | 是 | 已覆盖 `update_track`（名称）；颜色 M4 |
| 换乐器（单轨或多轨） | ClipMenu / 选区菜单 → 换乐器 | `setTrackInstrumentId` | 否 | 已覆盖 `update_track` |
| 全部轨道换乐器 | ProjectMenu → 重构 → 换乐器 | 逐轨调用 `setTrackInstrumentId` | 否 | `update_track` 扩展成支持 `tracks: "all"`（M4） |
| 改 MIDI 通道 | ClipMenu / 选区菜单 → 通道 | `setTrackChannel` | 否 | `update_track` 加 `channel`（M4） |
| 复制轨道、转为独立轨道、从选区新建轨道 | F5 / F6 / ⇧⌘X | 见第 1、2 节 | 否 | run_command |
| 打开乐器窗口、路由、键位映射（EditCurrentInstrument*） | F4 / ⇧F4 | 插件窗口、乐器页 | 窗口 | 暂不做 |

### 4. 时间轴：速度、调号、拍号、段落标记

处理代码：`RollBase::handleCommandMessage`（RollBase.cpp 1368 行起）和 TimelineMenu。

| 命令 / 操作 | 快捷键 | 入口 | 底层调用 | 弹窗 | AI 覆盖 |
|---|---|---|---|---|---|
| AddKeySignature | — | 时间轴菜单（右键点卷帘顶部） | KeySignatureDialog（边改边生效） | 是 | 已覆盖 `set_key` |
| CursorEditHarmonicContext | F9 | — | 编辑播放头处的调号，没有就新建 | 是 | 已覆盖 `set_key`（同一位置已有调号时替换） |
| AddTimeSignature / CursorEditTimeContext | — / ⌥F9 | 时间轴菜单 | TimeSignatureDialog | 是 | 已覆盖 `set_time_signature` |
| AddAnnotation | — | 时间轴菜单 | AnnotationDialog（文字、颜色、长度） | 是 | 已覆盖 `add_marker`（M4 加颜色和长度） |
| 修改或删除已有的调号、拍号、段落标记 | 点击（弹窗）、拖动、Shift+Delete | 时间轴上的 Large 组件 | `sequence->change(...)`、`remove` | 部分 | 新工具 `edit_timeline_event`（M3） |
| ProjectSetOneTempo | — | ProjectMenu | `setOneTempoForProject` | 是（TempoDialog） | 已覆盖 `set_tempo` |
| ProjectTempoUp1Bpm / Down1Bpm | — | ProjectMenu | `shiftTempoForProject` | 否 | 已覆盖 `set_tempo`；run_command |
| 跳到某个段落标记 | — | TimelineMenu、命令面板 | `seekToBeat` | 否 | 不需要（`play` 可以指定起始小节） |

### 5. 播放、录音、循环

| 命令 / 操作 | 快捷键 | 入口 | 底层调用 | AI 覆盖 |
|---|---|---|---|---|
| TransportPlaybackStart / FastPlaybackStart | Return / ⌥Return | 播放按钮；双击卷帘顶部 | `startPlayback(速度)` | 已覆盖 `play`（不做加速播放） |
| TransportStop | Escape | 播放按钮 | `stopPlaybackAndRecording`。不在播放时按，相当于"紧急静音"：停掉所有声音、清空选区、取消循环 | 已覆盖 `stop` |
| TransportRecordingAwait / RecordingStart | F12、⌘Return / ⇧Return | 录音按钮 | MIDI 录音 | 暂不做（要人来弹奏） |
| 循环区间 | F11；拖动卷帘顶部的循环起止标记 | 选区菜单、右侧栏 | `togglePlaybackLoop`、`setPlaybackLoop` | 新工具 `set_loop`（M3） |
| 点击卷帘顶部跳转 | 单击 / 拖动 | RollHeader | `seekToBeat` | 不需要（`play` 自带起点） |
| TimelineJumpNext / Previous / Home / End | . / , / Home / End | 左侧栏 | 跳到下一个/上一个锚点 | 不需要 |
| ToggleMetronome | ⌘M | 右侧栏 | 节拍器开关 | 不需要 |
| 选择 MIDI 输入设备 | — | 播放区菜单 | — | 暂不做 |

### 6. 工程级操作

| 命令 / 操作 | 快捷键 | 入口 | 底层调用 | 弹窗 | AI 覆盖 |
|---|---|---|---|---|---|
| ProjectTransposeUp / Down | — | ProjectMenu | `PatternOperations::transposeProject` | 否 | 新工具 `transpose_project`（M4） |
| ImportMidi | — | ProjectMenu | 系统文件框 → `ProjectNode::importMidi(stream)` | 文件框 | 新工具 `import_midi(path)`（M4） |
| ExportMidi | ⌘E | ProjectMenu | 系统文件框 → `exportMidi(stream)` | 文件框 | 新工具 `export_midi(path)`（M4） |
| RenderToWAV / FLAC / OGG | ⌘R / ⇧⌘R / — | ProjectMenu | RenderDialog → `Transport::startRender` | 是 | 新工具 `export_audio(path, format)`（M4），和 `render_audio` 共用 `startRenderRange` |
| 编辑工程信息（标题、作者、描述、许可证） | — | 工程页 | `ProjectMetadata::setFullName / setAuthor / setDescription / setLicense` | 否 | 新工具 `update_project_info`（M4） |
| 转换音律 | — | ProjectMenu → 重构 | `remapNotesToTemperament` + `remapKeySignaturesToTemperament` | 否 | 暂不做（v1 只支持十二平均律） |
| 新建工程 | — | Dashboard、命令面板 | 系统文件框 → `RootNode::addEmptyProject` | 文件框 | 新工具 `new_project(name)`（M4） |
| 打开工程 | — | Dashboard、命令面板、WorkspaceMenu | `Workspace::loadRecentProject` / `RootNode::openProject` | 否 | 新工具 `open_project`（M4） |
| 卸载工程 | — | ProjectMenu | `Workspace::unloadProject(id, false)` | 否 | 暂不做 |
| DeleteProject | — | ProjectMenu | 两次确认 → `unloadProject(id, true)` | 是 | 暂不做（危险） |

### 7. 视图、导航、编辑模式、光标（全部不需要）

AI 通过 VisualDriver 控制视图，通过工具参数指定目标，所以下面这些都不需要。

| 类别 | 命令 |
|---|---|
| 切换页面和视图 | SwitchBetweenRolls（Tab）、SwitchToEditMode（Page Up）、SwitchToArrangeMode（Page Down）、SwitchToVersioningMode（⌘S）、ShowPreviousPage / ShowNextPage（⌘← / ⌘→）、BreadcrumbsMenu（F10） |
| 缩放和平移 | ZoomIn（Z）、ZoomOut（⇧Z）、ToggleLockZoomLevel（⌥Z）、ViewportPan*（空格 + 方向键/HJKL）、StartDragViewport / EndDragViewport（按住空格）、ToggleBottomMiniMap（B） |
| 编辑模式 | EditModeDefault（1）、EditModeDraw（2）、EditModeKnife（3）、EditModePan、EditModeSelect |
| 键盘光标 | CursorMove*（H/J/K/L）、CursorSelect*（⇧H/J/K/L）、CursorInteract（I） |
| 撤销重做 | Undo（⌘Z）、Redo（⇧⌘Z）：AI 不主动撤销，用户用"撤销本轮" |
| 命令面板和脚本编辑器入口 | CommandPalette（`、⌘P、⌘G）、CommandPaletteWithMode（/ 等）、ScriptEditor（⌘`）。脚本的能力由 `run_script` 提供（M4） |

### 8. 浮层工具（和弦、琶音、重配音阶）

这三个浮层都是模态的，内部的按键命令 AI 不需要；它们的能力用新工具直接调用底层函数实现。

| 浮层 | 内部命令 | 底层能力 | AI 覆盖 |
|---|---|---|---|
| ChordPreviewTool | ChordToolPreset1–12、Next/PreviousPreset、RootKeyUp/Down、BeatShiftLeft/Right、DismissApply/Cancel | 按预设（`Resources/chords.json`，`Config().getChords()`）在指定位置插入和弦 | 新工具 `add_chords`（M4）：支持预设名和和弦记号（`Am7/G`，需要把 ChordCompiler 从 `CommandPaletteChordConstructor.cpp` 里抽出来） |
| ArpPreviewTool | MenuDismiss | `SequencerOperations::arpeggiate`，预设来自 `Config().getArpeggiators()` | 新工具 `arpeggiate`（M4） |
| RescalePreviewTool | MenuDismiss | `SequencerOperations::rescale`，音阶来自 `Config().getScales()` | 新工具 `rescale`（M4） |
| 命令面板的和弦构造器 | 输入和弦名，回车插入 | ChordCompiler + 插入音符 | 同 `add_chords` |

### 9. 只在菜单里出现的操作（没有命令 ID，用 `withAction` 回调实现）

| 菜单 | 操作 | 底层调用 | AI 覆盖 |
|---|---|---|---|
| ClipMenu、PatternRollSelectionMenu | 参数化修饰器：添加、开关、上移/下移、删除、全部关闭、全部应用、全部删除；琶音修饰器的速度；重构修饰器的参数 | `Clip::withModifiers / withUpdatedModifier / withShiftedModifier / withRemovedModifier` + `Pattern::change`；`PatternOperations::applyModifiersStack`、`toggleMuteModifiersStack`。修饰器类型有琶音、调音，以及重构（倒影、逆行、去重叠、合并、和弦转位、调内移调、吸附到调内、连奏、断奏、量化） | 新工具 `set_clip_modifiers`、`apply_clip_modifiers`（M4） |
| ClipMenu、PatternRollSelectionMenu | 换通道、换乐器 | `setTrackChannel`、`setTrackInstrumentId` | 见第 3 节 |
| PianoRollSelectionMenu、命令面板 | 把选中的音符移到另一条轨道 | `SequencerOperations::moveSelection` | 新工具 `move_notes_to_track`（M4） |
| PianoRollSelectionMenu | 重配音阶、琶音（按预设） | `rescale`、`arpeggiate` | 见第 8 节 |
| ProjectMenu | 添加轨道、添加自动化、渲染、全部换乐器、转换音律、卸载、删除 | 见第 3、6 节 | 见第 3、6 节 |
| TimelineMenu | 加段落标记/调号/拍号；跳到某个段落标记 | 见第 4 节 | 见第 4 节 |
| InstrumentMenu、AudioPluginSelectionMenu、InstrumentNodeSelectionMenu、OrchestraPitMenu | 打开插件窗口、乐器编辑器、键位映射、重命名乐器、添加乐器或效果、删除、路由连线、扫描插件 | AudioCore / 插件宿主 | 暂不做 |
| WorkspaceMenu | 打开设置页、乐器页、其他工程 | 页面导航 | 打开工程见第 6 节，其余不需要 |
| VersionControlMenu | 快速暂存、全部提交、全部重置 | 见第 11 节 | 见第 11 节 |

### 10. 鼠标手势

| 位置 | 手势 | 效果 | 底层 | AI 覆盖 |
|---|---|---|---|---|
| 钢琴卷帘空白处 | 单击或拖动（默认/画笔模式） | 画新音符 | `addNewNote`、`startDrawingNewNote` | 已覆盖 `add_notes` |
| | 框选 | 选中音符 | Lasso | 不需要（工具参数指定目标） |
| | 右键拖动；擦除模式 | 删除划过的音符 | `startErasingEvents` | 已覆盖 `remove_notes` |
| | 切刀模式拖过音符 | 把音符切成两段 | `SequencerOperations::cutNotes` | 新工具 `split_notes`（M4） |
| | 合并手势（由 `RollBase::isMergeToolEvent` 判断） | 合并两个音符 | `SequencerOperations::mergeNotes` | 新工具 `merge_notes`（M4） |
| | 双击空白处 | 打开和弦工具 | `showChordTool` | 见 `add_chords` |
| 音符（NoteComponent） | 拖动 | 改音高和位置 | `startDragging` | 已覆盖 `modify_notes` |
| | Shift + 拖动 | 复制后再移动 | 拖动开始时复制 | 已覆盖 `add_notes` / `copy_bars` |
| | 拖动左右边缘 | 改起点或长度 | `startResizingLeft / Right` | 已覆盖 `modify_notes` |
| | Shift + 拖动边缘；选区两端的缩放手柄（NoteResizerLeft/Right） | 按比例缩放一组音符的时间 | `startGroupScalingLeft / Right` | 新增 `transform_notes` 操作 `scale_time`（M4）；这段逻辑在界面组件里，要抽出来 |
| | 力度调整手势 | 改力度 | `startTuning` | 已覆盖 `modify_notes`（改 v） |
| 力度面板（VelocityEditor） | 拖动单个力度；画一条线批量改 | 改力度 | `changeVolumeLinear / Multiplied / Sine` | 已覆盖 `transform_notes: velocity`（M4 加渐变参数：起止力度、曲线形状） |
| 自动化面板（AutomationEditor 及其事件、连线、曲线组件） | 添加、拖动、删除自动化点；调整曲线 | AutomationSequence 增删改 | 新工具 `set_automation`（M4） |
| 编排视图里的 clip（ClipComponent） | 拖动 | 移动 clip | `startDragging` | 新工具 `move_clips`（M4） |
| | Shift + 拖动 | 复制出新的 clip 实例 | `PatternOperations::duplicateSelection` | 新工具 `add_clip`（M4） |
| | 双击 | 进入这个 clip 的钢琴卷帘 | — | 不需要 |
| | 右键拖动；擦除模式 | 删除 clip | — | run_command `DeleteClips` |
| 编排视图里的自动化 clip | 双击速度点 | 改速度（TempoDialog） | — | 已覆盖 `set_tempo` / `set_automation` |
| 编排视图空白处 | 单击或画笔 | 新建 clip | `PatternRoll::addNewClip` | 新工具 `add_clip`（M4） |
| | 切刀模式 | 切开 clip | — | 暂不做 |
| 卷帘顶部（RollHeader） | 单击、拖动 | 跳转播放头 | `seekToBeat` | 不需要 |
| | 拖动循环标记 | 改循环区间 | `setPlaybackLoop` | 新工具 `set_loop`（M3） |
| | 双击；中键 | 从这里开始播放 | `startPlayback` | 已覆盖 `play` |
| | 右键 | 时间轴菜单 | 见第 4 节 | 见第 4 节 |
| | 按住 Shift 拖动 | 选择时间轴上的事件 | — | 不需要 |
| 时间轴上的调号、拍号、段落标记 | 拖动、拉长、点击编辑、删除 | `sequence->change / remove`；弹窗 | 新工具 `edit_timeline_event`（M3） |
| 底部小地图（ProjectMapsScroller） | 拖动、滚轮 | 导航 | — | 不需要 |
| 乐器编辑器（InstrumentEditor、连线、端口） | 拖动连线 | 路由 | — | 暂不做 |
| 键位映射页 | 点击编辑 | 键位映射 | — | 暂不做 |
| 版本控制页（RevisionComponent） | 点击选择版本 | — | — | 见第 11 节 |
| 脚本编辑器 | 编辑代码 | — | — | 由 `run_script` 提供（M4） |
| 标题栏导航、下拉菜单、菜单项、对话框拖动、各种按钮 | — | 导航或触发上面的命令 | — | 不需要 |
| 触控、平滑缩放、平移、滑动、长按控制器 | — | 手势基础设施 | — | 不需要 |

### 11. 版本控制

处理代码：`StageComponent`、`HistoryComponent`。

| 命令 | 效果 | AI 覆盖 |
|---|---|---|
| VersionControlCommitSelected / CommitAll | 提交（要填提交说明，ModalDialogInput） | 新工具 `vcs_commit(message)`（M4）；TurnManager 也可以用它在每轮前留快照 |
| VersionControlToggleQuickStash | 快速暂存所有改动，或者恢复；卷帘里也能触发 | 暂不做 |
| VersionControlResetSelected / ResetAll | 丢弃改动 | 暂不做（危险） |
| VersionControlCheckout | 检出某个版本（有未提交改动时会先确认） | 暂不做（危险） |
| VersionControlSelectAll / SelectNone | 选择要提交的改动 | 不需要 |

### 12. 乐器、键位映射、节拍器、音源

| 命令 / 操作 | 处理位置 | AI 覆盖 |
|---|---|---|
| ScanAllPlugins / ScanPluginsFolder | OrchestraPitPage | 暂不做 |
| KeyMapReset / LoadScala / Next·PreviousPage / Next·PreviousChannel / CopyToClipboard / PasteFromClipboard | KeyboardMappingPage | 暂不做 |
| SavePreset / SelectPreset / SelectNextPreset / SelectPreviousPreset | 键位映射页、各个对话框、组合框 | 不需要 |
| 内置 SoundFont 音源：选 .sf2 文件（Browse）、选预设（SelectPreset） | SoundFontSynthAudioPlugin 的编辑器 | 待定：如果需要"换个音色"，可以加 `set_instrument_preset`（M4 之后） |
| OpenMetronomeSample / ResetMetronomeSample / ShowMetronomeSettings | 节拍器音源和编辑器 | 暂不做 |

### 13. 设置

| 命令 | 处理位置 | AI 覆盖 |
|---|---|---|
| SelectAudioDeviceType / SelectAudioDevice / SelectSampleRate / SelectBufferSize / SelectMidiInputDevice / SelectMidiOutputDevice / SelectMidiNoOutputDevice | AudioSettings | 暂不做（系统设置） |
| SelectLanguage / SelectFont | UserInterfaceSettings | 暂不做 |
| 主题、界面缩放、OpenGL、原生标题栏、动画等开关 | 设置页的各个组件 | 暂不做 |

### 14. 对话框

| 对话框 | 打开它的操作 | 确定时做什么 | AI 覆盖 |
|---|---|---|---|
| TempoDialog | 设置速度、双击速度点 | 调用 `onOk(bpm)` | 已覆盖 `set_tempo` |
| KeySignatureDialog | 加调号、F9 | 边改边生效，确定时只是关闭；可以删除 | 已覆盖 `set_key` + `edit_timeline_event` |
| TimeSignatureDialog | 加拍号、⌥F9、轨道拍号 | 边改边生效；可以删除 | 已覆盖 `set_time_signature`；轨道拍号 M4 |
| AnnotationDialog | 加段落标记 | 边改边生效；可以删除 | 已覆盖 `add_marker` + `edit_timeline_event` |
| TrackPropertiesDialog | F2 | 改名称和颜色 | 已覆盖 `update_track` |
| RenderDialog | ⌘R 等 | 选路径和格式后渲染 | 新工具 `export_audio`（M4） |
| ModalDialogInput 预设 | 重命名段落标记/乐器/轨道、新建轨道、改拍号、删除工程确认、提交说明、新建琶音预设、新建工程、保存预设 | 调用 `onOk(文本)` | 按对应功能，见上面各节 |
| ModalDialogConfirmation 预设 | 删除工程、强制检出、丢弃改动 | 调用 `onOk()` | 暂不做 |

### 15. 界面内部命令（全部不需要）

下面这些命令只在菜单、对话框、组合框、命令面板、脚本编辑器内部使用，AI 不会用到：

- **菜单**：Menu*（Dismiss、Select、CursorUp/Down/PageUp/PageDown、Forward、Back、CursorHide、CursorTryExitUp/Down）
- **对话框**：Dialog*（DismissCancel、DismissApply、DismissDelete、Next/PreviousPreset、Preview/StopPreviewPreset、ShowPresetsList）
- **组合框**：Combo*、ToggleShowHideCombo
- **命令面板**：CommandPalette*（Clear、Dismiss、Cursor*）
- **脚本编辑器**：ScriptEditor*（Dismiss、RunScript、Reevaluate、CopyOutput、ToggleComment、Find、FindNext、FindPrevious）
- **其他内部命令**：DismissModalComponentAsync、IconButtonPressed、Browse、InitWorkspace

---

### 16. 新工具汇总（按里程碑）

| 里程碑 | 工具 |
|---|---|
| v1（M2） | 第二部分 5.2 节的全部工具 + `run_command` |
| M3 | `set_loop`、`edit_timeline_event`，以及已经规划的 `render_audio` |
| M4 | 编排：`add_clip`、`move_clips`、`update_clips`、`remove_clips`<br>修饰器：`set_clip_modifiers`、`apply_clip_modifiers`<br>自动化：`create_automation_track`、`set_automation`<br>音符：`split_notes`、`merge_notes`、`move_notes_to_track`、`transform_notes: scale_time`<br>和声：`arpeggiate`、`rescale`、`add_chords`<br>工程：`transpose_project`、`import_midi`、`export_midi`、`export_audio`、`update_project_info`、`new_project`、`open_project`<br>其他：`vcs_commit`、`set_track_time_signature`、`run_script`<br>参数扩展：`update_track` 加颜色和通道、支持全部轨道；`set_tempo` 加范围；`add_marker` 加颜色和长度；`transform_notes: velocity` 加渐变 |
| 待定 | `set_instrument_preset` |

---

## 第四部分　工具实现规格（对照源码）

### 0. 核对后的重要发现

下面这些发现会改变工具的写法，或者需要写进系统提示词。每一条在后面对应的工具里都有展开。

| # | 发现 | 依据 | 影响 |
|---|---|---|---|
| 1 | 新建钢琴轨道用的模板会**放一个占位音符**：中央 C，从 0 拍开始，长 4 拍，力度 0.5 | `SequencerOperations::createPianoTrackTemplate`（SequencerOperations.cpp 3041 起） | `create_track` 不用这个函数，改用不带占位音的模板。脚本编辑器里的 `makePianoTrackTemplate`（ScriptingPlayground.cpp）就是这样写的 |
| 2 | 音阶库里**没有叫 Major / Minor 的音阶**，大调叫 Ionian、自然小调叫 Aeolian；同名音阶在不同音律里各有一份，资源 id 是"名字 + 音律周期"，例如 `Ionian12` | `Resources/scales.json`；`Scale::getResourceId()`（Scale.cpp 312） | `set_key` 要有别名表，并且按当前音律的周期查找 |
| 3 | 所有拍位置都会**四舍五入到 1/16 拍**（`roundBeat`），所以真正的三连音位置（1/3 拍）表示不出来 | `MidiEvent` 构造、`Note::withBeat` 等（Note.cpp、Common.h 283） | 系统提示词要说明：位置和时值必须是 1/16 拍（即 1/64 音符）的整数倍 |
| 4 | Helio 的 **tuplet 不是乐理上的连音**：它把一个音在自己的时值内**同音重复 N 次** | `Note::exportMessages`（Note.cpp 40 起） | `transform_notes: tuplets` 要在工具描述里写清楚，否则模型会当作三连音来用 |
| 5 | 量化的参数是"**每小节分成几格**"（4 = 四分音符，8 = 八分音符），而且以序列内的 0 拍为基准，**不看拍号，也不看 clip 偏移**；量化后重合的音会被删掉 | `doQuantize`、`SequencerOperations::quantize`（SequencerOperations.cpp 1843–1948） | `quantize` 的参数直接用"几分音符"；非 4/4 拍或者 clip 没对齐小节时，结果可能和预期不一样，要在工具描述里说明 |
| 6 | 速度只能在大约 **16–240 BPM** 之间（控制器值 0–1 和速度的换算） | `Transport::getTempoByControllerValue / getControllerValueByTempo`（Transport.cpp 98–108）、`Globals::maxMsPerBeat = 250` | `set_tempo` 先校验范围 |
| 7 | `setOneTempoForProject` 会**删掉多余的速度轨道**，并把速度轨道**重置成只有两个点**，原来的速度变化会全部丢失 | SequencerOperations.cpp 2683 起 | `set_tempo`（不带范围时）的工具描述要写明"会覆盖所有速度变化" |
| 8 | 力度类操作（随机、渐弱、整体增减）和 `deleteSelection`、`duplicateSelection`、`moveSelection` 都**只接受 Lasso**（界面选区），不接受普通的音符列表 | SequencerOperations.h | 这些操作由工具自己用 `changeGroup` / `insertGroup` / `removeGroup` 实现，公式照抄源码（见 2.9 节） |
| 9 | `transposeNotesAndKeys` 需要传一个"调号选区"（Lasso） | SequencerOperations.h | 移调用 `transposeNotes` |
| 10 | PatternOperations 里大部分 clip 操作也只接受 Lasso；`deleteSelection(Array<Clip>)` 在**一条轨道的所有 clip 都被删时，会删掉整条轨道** | PatternOperations.h；PatternOperations.cpp 99–155 | clip 工具直接操作 `Pattern`；`remove_clips` 要提示这种情况 |
| 11 | `PatternRoll::selectClip` 每次都会**清掉其他选中项** | PatternRoll.cpp 659 | `run_command` 选多个 clip 时，需要给 PatternRoll 加一个多选方法 |
| 12 | 工程信息（标题、作者、描述、许可证）的修改**不能撤销**；改标题会**重命名工程文件** | `ProjectMetadata::setFullName` → `ProjectNode::safeRename`（ProjectMetadata.cpp 68） | `update_project_info` 不纳入"撤销本轮"，执行前要确认 |
| 13 | 版本控制对象是 `VersionControlNode` 的 protected 成员，外面拿不到 | VersionControlNode.h 67 | `vcs_commit` 需要加一个访问方法 |
| 14 | 脚本在非 playground 模式下**在调用线程上同步执行**，最长允许 42 秒 | `ScriptEngine::evaluate`（ScriptEngine.cpp 28 起）、`getMaxEvaluationTimeMs` | 在消息线程上跑会卡住界面，要么缩短上限，要么换个线程执行 |
| 15 | 和弦记号解析器 `ChordCompiler` 是 `CommandPaletteChordConstructor.cpp` 里的文件内私有类 | 该文件 1181 行 | `add_chords` 要先把它抽成公共类 |
| 16 | `Note(sequence, key, beat, length, velocity)` 这个构造函数**不限制时值和力度**；`withLength` 会把时值限制为不小于 1/16 拍，`withVelocity` 会把力度限制在 0–1 | Note.cpp 26–33、Note::withLength / withVelocity | 新建音符统一写成 `Note(...).withLength(d).withVelocity(v)` |
| 17 | 音高只限制了下限 0（`jmax(0, key)`），没有上限 | `Note::withKey` 等 | 工具要自己按 `Temperament::getNumKeys()` 限制上限 |
| 18 | 事件 id 在 `createUniqueEventId` 生成时就登记为已用 | MidiSequence.cpp 199 | 一次批量新建很多音符不会出现重复 id |
| 19 | 时间轴上同一拍可以放多个调号或拍号 | 各个 Sequence 的 `insert` 都没有查重 | `set_key` / `set_time_signature` 先找同一拍上已有的事件，有就改，没有才新建 |
| 20 | `RootNode::openProject` 在"已经打开了"和"打开失败"两种情况下都返回 `nullptr` | RootNode.cpp 69 起 | `open_project` 要先自己判断是否已经打开 |
| 21 | 琶音至少要 3 个音；少于 3 个时，菜单会禁用这一项，代码里也有断言 | PianoRollSelectionMenu.cpp 316 起 | `arpeggiate` 先检查音符数 |
| 22 | clip 上有修饰器时，实际播放的是生成出来的音符（`GeneratedSequenceBuilder`），轨道里存的仍是原始音符 | Modifiers/GeneratedSequenceBuilder.h | `get_notes` 返回原始音符，并标明这个 clip 带了修饰器 |
| 23 | `ProjectNode::getTracks()` 会把时间轴的三条虚拟轨道（段落标记、调号、拍号聚合器）也算进去 | ProjectNode.cpp 395 起 | 列轨道时用 `findChildrenOfType<MidiTrackNode>()` |
| 24 | **坐标关系**：音符的绝对拍 = clip.beat + note.beat，绝对音高 = clip.key + note.key；编排视图里 clip 方框从序列的第一个音开始画 | PianoRoll::getEventBounds、PatternRoll.cpp 344 起 | 所有工具都要按这个关系换算 |

---

### 1. 共用基础

#### 1.1 线程

- 所有工具都在 JUCE 消息线程上执行：worker 线程用 `MessageManager::callAsync` 把工具投递过去，再用 `WaitableEvent` 等结果（第二部分 4.1）。
- 只有两种情况会跨线程：`render_audio` / `export_audio` 的等待和转码，在 worker 线程上做（见 3.1）；`run_script` 的执行见 4.24。

#### 1.2 查找工程、轨道、clip

| 要找的 | 用法 | 依据 |
|---|---|---|
| 当前工程 | `App::Workspace().getTreeRoot()->findActiveNode()`，如果它本身不是 `ProjectNode`，再调用 `findParentOfType<ProjectNode>()` | MainLayout.cpp 里的 `findParentProjectOfSelectedNode` |
| 一轮固定用的工程 | 在 `begin_turn` 时记下 `ProjectNode*` 和 `getId()`，整轮都用它 | — |
| 所有真实轨道 | `project.findChildrenOfType<MidiTrackNode>()`；钢琴轨道和自动化轨道分别用 `findChildrenOfType<PianoTrackNode>()`、`<AutomationTrackNode>()` | 发现 23 |
| 按 id 找轨道 | `project.findTrackById<PianoTrackNode>(trackId)` | ProjectNode 模板方法，ScriptingPlayground 和 SequencerOperations 都在用 |
| 速度轨道 | 自动化轨道中 `isTempoTrack()` 为真的那条（控制器号 81，`MidiTrack::tempoController`） | MidiTrack.h |
| 轨道的 clip | `track->getPattern()->getClips()`，已经按 beat 排好序；"第一个 clip"就是 `getUnchecked(0)` | Pattern.h |
| 时间轴 | `project.getTimeline()->getKeySignaturesSequence() / getTimeSignaturesSequence() / getAnnotationsSequence()` | ProjectTimeline.h |
| 音律 | `project.getProjectInfo()->getTemperament()`：提供 `getPeriodSize()`、`getNumKeys()`、`getMiddleC()` | Temperament.h 61–64 |
| 乐器 | `App::Workspace().getAudioCore().getInstrumentsExceptInternal()`（不包括节拍器）；按名字匹配后用 `getIdAndHash()` 作为轨道的乐器 id；反查用 `findInstrumentById(id)`，它按 id 子串和 hash 子串匹配 | AudioCore.cpp 277–316 |
| 音阶 | `App::Config().getScales()->getAll()`，再按 `getBasePeriod() == 音律周期` 和 `getUnlocalizedName()` 过滤 | 发现 2 |
| 琶音预设 | `App::Config().getArpeggiators()->getAll()` | ArpeggiatorsCollection.h |
| 和弦预设 | `App::Config().getChords()->getAll()`（`Resources/chords.json`：3、sus2、sus4、6、7、7 sus2、7 sus4、9、add9、aug、dim） | ChordsCollection.h |

#### 1.3 坐标换算（放在 `MusicNotation` 里）

**小节:拍 → 内部 beat**
- 记法：`"小节:拍"`，都从 1 开始；拍 = 四分音符，可以有小数，例如 `"5:2.5"`。
- 算法：
  1. 读取时间轴上的拍号序列，按 beat 排序；没有拍号时按 4/4（`Globals::Defaults::timeSignatureNumerator/Denominator`）。
  2. 从 0 拍开始，逐段累加：每一段的小节长度 = `TimeSignatureEvent::getBarLengthInBeats()`，一直累加到目标小节。拍号事件不在小节线上时，以事件所在的拍作为新一段的起点。
  3. 结果 = 目标小节的起点 + (拍 − 1)。
- 反方向（beat → 小节:拍）用同样的分段表。
- v1 不处理轨道自己的拍号（`TimeSignaturesAggregator` 在选中带覆盖拍号的轨道时会用它；第二部分里已列为不做）。

**音名 ↔ 音高（v1 只支持十二平均律）**
- 解析：字母 C=0、D=2、E=4、F=5、G=7、A=9、B=11；`#` +1、`b` −1、`x` +2、`bb` −2；音高 = 12 × (八度 + 1) + 字母值 + 升降号。
- 例子：C4 = 60，和 `Temperament::getMiddleC()` = 12 × 5 一致，Helio 界面也显示为 C4（`displayedPeriodNumForMiddleC = 4`）。这种算法能自然处理跨八度的写法：B#3 = 60，Cb4 = 59。
- 输出：音名用 `Resources/temperaments.json` 里 12edo 周期名的第一个写法（C、C#、D、Eb、E、F、F#、G、G#、A、Bb、B），八度 = 音高 / 12 − 1。
- 限制：结果限制在 0 到 `getNumKeys() − 1` 之间（发现 17）。
- 如果当前工程不是十二平均律（`getPeriodSize() != 12`），音符类工具返回错误："v1 只支持十二平均律"。

**时值**
- `"1/4"` = 1 拍，`"1/8"` = 0.5 拍，`"3/8"` = 1.5 拍，`"1"` = 4 拍；数字表示拍数。
- 转换后必须是 1/16 拍的整数倍，并且不小于 `Globals::minNoteLength`（1/16 拍），否则返回错误（发现 3）。

**力度**：0–1，不填时默认 0.5。

**clip 偏移**：`note.beat = 绝对拍 − clip.beat`，`note.key = 绝对音高 − clip.key`（发现 24）。

#### 1.4 短 id

- 音符：`n` + 会话内的序号；映射到 `(轨道 id, MidiEvent::Id)`。`MidiEvent::Id` 是 int32（MidiEvent.h 28）。
- 轨道：`t` + 序号，映射到 `getTrackId()` 返回的字符串。
- clip：`c` + 序号，映射到 `(轨道 id, Clip::Id)`。`Clip::Id` 是 int32（Clip.h）。
- 时间轴事件：`k`（调号）、`s`（拍号）、`m`（段落标记）+ 序号。
- **查找方式**：每次都从序列里**重新查当前对象**：按 id 遍历 `sequence` 找到 `getId()` 相同的那个，再取它的副本。不能缓存 Note 对象，因为 `changeGroup` / `removeGroup` 是按排序位置和 id 去找原对象的（PianoSequence.cpp `indexOfSorted`）。

#### 1.5 NoteSubset（新增，给 SequencerOperations 用）

```cpp
// Source/Core/Agent/NoteSubset.h
class NoteSubset final : public NoteListBase
{
public:
    explicit NoteSubset(Array<Note> notes) : notes(std::move(notes)),
        id(Random::getSystemRandom().nextInt64()) {}
    int size() const noexcept override { return this->notes.size(); }
    const Note &getNoteUnchecked(int i) const override { return this->notes.getReference(i); }
    UndoActionId generateTransactionId(int actionId) const override { return actionId + this->id; }
private:
    Array<Note> notes;   // 必须是序列里当前对象的副本（见 1.4）
    int64 id;
};
```

- 依据：`NoteListBase` 只要求这三个方法（PianoSequence.h 24–36）。`Lasso::generateTransactionId` 的写法是"动作 id + 随机 id"（Lasso.h 213 起）。
- 要求：所有音符必须来自同一条序列。`SequencerOperations::getPianoSequence(notes)` 是从第一个音符取序列的。

#### 1.6 撤销约定

- **轮次 id**：开始时 `project.checkpoint(轮次 id)`，结束时 `getUndoStack()->mergeTransactionsUpTo(轮次 id)`（UndoStack.cpp 442 起）。轮次 id 是 `(int64(1) << 40) | 序号`，`UndoActionId` 是 int64（UndoActionIDs.h）。
- **工具调用规则**：所有写操作都传 `undoable = true`；SequencerOperations 里的函数都传 `shouldCheckpoint = false`。这些函数内部有 `jassert(undoable || !shouldCheckpoint)`，这种组合是允许的。
- **合并的前提**：本轮没有任何改动时，不要调用 `mergeTransactionsUpTo`，因为它找不到 id 会断言。判断依据是 ChangeRecorder 有没有记录到改动。
- **不能撤销的操作**：`update_project_info`、`new_project`、`open_project`、`import_midi`、`vcs_commit`、导出类工具。这些工具在卡片上标"不能撤销"。

#### 1.7 ChangeRecorder

- 只在工具执行期间挂到 `ProjectNode::addListener` 上，执行完马上摘掉。
- 接收的事件：`onAddMidiEvent`、`onChangeMidiEvent`、`onRemoveMidiEvent`、`onAddClip`、`onChangeClip`、`onRemoveClip`、`onAddTrack`、`onRemoveTrack`、`onChangeTrackProperties`（ProjectListener.h 34–75）。
- 时间轴事件（调号、拍号、段落标记）也走这几个回调，按事件类型区分。

#### 1.8 视图跟随要用的接口

| 动作 | 接口 | 依据 |
|---|---|---|
| 切到某条钢琴轨道的某个 clip | `project.setEditableScope(clip, false)`；它内部会调 `item->setSelected(clip)`，进而切换页面 | ProjectNode.cpp 273 |
| 切到编排视图 | `project.selectFirstChildOfType<PatternEditorNode>()` | MainLayout `SwitchToArrangeMode` |
| 缩放 | `PianoRoll::zoomToArea(minKey, maxKey, minBeat, maxBeat)`、`RollBase::zoomToArea(minBeat, maxBeat)`；没有动画；beat 超出 `getFirstBeat()`/`getLastBeat()` 会断言 | PianoRoll.cpp 499、RollBase.cpp 482 |
| 选中音符 | `PianoRoll::selectEvents(notes, true)`；只会选中当前可编辑 clip 里的音符 | PianoRoll.cpp 1237 |
| 选中 clip | `PatternRoll::selectClip(clip)`，会清掉其他选中项（发现 11） | PatternRoll.cpp 659 |
| 取当前卷帘 | `project.getLastFocusedRoll()` → `SequencerLayout::getRoll()`，再 `dynamic_cast` 成 PianoRoll / PatternRoll | ProjectNode.cpp 180 |

#### 1.9 错误约定

- 工具结果：`{isError, summary, details}`（第二部分 5.3）。
- **参数错误**：`summary` 写清楚是哪个参数、什么原因，例如"bars '9-4'：起点大于终点"。
- **找不到对象**：例如"音符 n12 不存在，可能已被删除，请先调用 get_notes"。
- **部分成功**：`isError = false`，`summary` 里列出被跳过的项和原因。

---

### 2. v1 工具

每个工具按同一个顺序写：**参数 / 返回 / 步骤 / 撤销 / 视图 / 校验和坑**。

#### 2.1 `get_project`

- **参数**：无。
- **返回**：
  - 工程：标题（`getProjectInfo()->getFullName()`）、音律名、长度（`getProjectBeatRange()` 换算成小节）、当前播放头（`getTransport().getSeekBeat()` 换算成小节:拍）。
  - 速度：速度轨道第一个点的 `getControllerValueAsBPM()`；速度点超过 2 个时，列出前 8 个变化点。没有速度轨道时是 120（`Globals::Defaults::tempoBpm`）。
  - 调号、拍号、段落标记：从时间轴三条序列读出，位置换算成小节:拍。
  - 轨道：短 id、名字、类型（钢琴 / 自动化 / 速度）、乐器名（`findInstrumentById` 后 `getName()`）、通道、音符数、音域、拍范围、clip 列表（短 id、起始小节、移调 `getKey()`、音量 `getVelocity()`、静音、独奏、修饰器描述 `getDescription()`）。
  - 可用乐器名列表。
  - 当前页面和当前轨道；本轮开始时截取的选区（见 1.4 的短 id）。
- **步骤**：只读，不需要撤销，不触发视图跟随。
- **坑**：轨道列表不要用 `getTracks()`（发现 23）。

#### 2.2 `get_notes`

- **参数**：`track`；`bars`（可选，如 `"5-8"`）；`clip`（可选，默认第一个 clip）。
- **返回**：每行一个音：`n41 C4 5:1 1/8 0.6`，位置和音高都换算成绝对值。clip 带修饰器时，在开头加一行说明（发现 22）。
- **步骤**：遍历 `sequence`，用 `dynamic_cast<Note*>` 取出音符，按范围过滤；超过 400 个音时只返回前 400 个，并说明还剩多少。
- **坑**：同一条轨道的多个 clip 共用一份音符（Clip.h 的注释："Clip is an instance of a sequence"），所以返回的音符要注明是按哪个 clip 换算的。

#### 2.3 `create_track`

- **参数**：`name`；`instrument`（可选，乐器名）；`at_bar`（可选，默认 1）。
- **返回**：新轨道的短 id。
- **步骤**：
  1. 按 ScriptingPlayground.cpp 里的 `makePianoTrackTemplate` 写一个不带占位音的模板函数（发现 1）。做法：`make<PianoTrackNode>(name)` → 在 `at_bar` 对应的 beat 插入一个 clip → 从 `ColourIDs::getColoursList()` 随机选颜色 → `setTrackInstrumentId(id, false, dontSendNotification)` → `serialize()`。
  2. `project.getUndoStack()->perform(new PianoTrackInsertAction(project, &project, 模板, name))`。构造函数签名见 PianoTrackActions.h 33–39；ProjectMenu.cpp 437 的用法相同。
  3. 用 `findTrackById<PianoTrackNode>(outTrackId)` 取回新轨道。
- **撤销**：已在本轮事务里。
- **视图**：切到新轨道的钢琴卷帘。
- **校验和坑**：
  - 名字重复时，用 `SequencerOperations::generateNextNameForNewTrack(name, allNames)` 生成新名字。
  - 找不到乐器时用默认乐器（`getDefaultInstrument()`），并在返回结果里说明。
  - ScriptingPlayground 的 `makePianoTrack` 遇到同名轨道会先删掉旧的，这里**不照搬**这个行为。

#### 2.4 `update_track`

- **参数**：`track`；`name`、`instrument`（可选）；v1 先不做 `channel`、`colour`。
- **步骤**：`setTrackName(name, true, sendNotification)` / `setTrackInstrumentId(id, true, sendNotification)`。传 `undoable = true` 时，会生成 `MidiTrackRenameAction` / `MidiTrackChangeInstrumentAction`（MidiTrackNode.cpp 169、228）。
- **坑**：值和原来相同时函数会直接返回，不产生撤销记录，结果里写"未改变"。

#### 2.5 `delete_track`

- **参数**：`track`。
- **步骤**：先确认（第二部分 5.6），再调用 `project.removeTrack(*track)`。它内部对钢琴轨道 perform `PianoTrackRemoveAction`，对自动化轨道 perform `AutomationTrackRemoveAction`，自己不开新事务（ProjectNode.cpp 372 起）。
- **视图**：删完后如果没有钢琴轨道了，Helio 会自动切到编排视图（同一段代码）。
- **坑**：不允许删除速度轨道以外的时间轴虚拟轨道；它们本来也不在 `findChildrenOfType<MidiTrackNode>` 的结果里。

#### 2.6 `add_notes`

- **参数**：`track`；`notes: [{p, t, d, v?}]`；`replace_bars`（可选）；`clip`（可选，默认第一个 clip）。
- **返回**：新增数量、范围、音域、新音符的短 id 区间；有跳过的音时列出原因。
- **步骤**：
  1. 按 1.3 节换算，再减去 clip 偏移。
  2. 每个音写成 `Note(sequence, key, beat, 0.f, 0.f).withLength(len).withVelocity(v)`（发现 16）。构造函数会生成新 id（MidiEvent.cpp 29–34），批量新建是安全的（发现 18）。
  3. 有 `replace_bars` 时，先用 `removeGroup(范围内的音, true)` 清空这个范围。
  4. `sequence->insertGroup(notes, true)`，会生成 `NotesGroupInsertAction`（`PianoSequence::insertGroup`）。
- **视图**：切到这条轨道，选中新音符。
- **校验和坑**：
  - 同一个音（音高和起点都相同）出现两次时，保留第一个。
  - 时值必须是 1/16 拍的整数倍（发现 3）。
  - 一次最多 2000 个音。
  - 不需要给新音符 id 去重，它们一定是新的。

#### 2.7 `remove_notes`

- **参数**：`track`；`ids`，或者 `bars` 加可选的 `pitch_range`。
- **步骤**：从序列里取出当前对象的副本（1.4）→ `removeGroup(group, true)`。
- **确认**：超过 64 个音时先确认（第二部分 5.6）。
- **坑**：`removeGroup` 里有断言，同一组里不能有重复的音（见 `PianoSequence::removeGroup` 里的注释）。

#### 2.8 `modify_notes`

- **参数**：`track`；`edits: [{id, p?, t?, d?, v?}]`，也可以写增量 `dp`、`dt`、`dd`、`dv`。
- **步骤**：取当前对象 → 用 `withKey / withBeat / withLength / withVelocity` 或 `withDeltaKey / withDeltaBeat / withDeltaLength / withDeltaVelocity` 生成新值 → `changeGroup(before, after, true)`。只改了一个音时，内部会自动改用 `NoteChangeAction`（`PianoSequence::changeGroup`）。
- **坑**：音高要限制上限（发现 17）。

#### 2.9 `transform_notes`

- **参数**：`track`；`target`（`ids` / `bars` / `"selection"`）；`op`；`params`。
- **通用步骤**：取出目标音符的当前副本 → 构造 `NoteSubset` → 调用下表里的函数，传 `undoable = true, shouldCheckpoint = false`。

| op | 调用 | 参数 | 依据和注意 |
|---|---|---|---|
| `transpose` | `transposeNotes(subset, semitones, true, false, false)` | `semitones`：整数 | SequencerOperations.cpp 1410。不用 `transposeNotesAndKeys`（发现 9） |
| `transpose_in_scale` | `shiftInScaleKeyRelative(subset, clip, keySignaturesSequence, 默认音阶, steps, true, false)` | `steps`：音阶内的步数 | 1587 起。时间轴没有调号时用"默认音阶"；PianoRoll 传的是 `temperament->getHighlighting()`，这里照用 |
| `align_to_scale` | 同上，`steps = 0` | — | 不在调内的音吸附到最近的调内音 |
| `quantize` | `quantize(subset, 格子, true, false)` | `grid`："1/4"→4、"1/8"→8、"1/16"→16、"1/32"→32 | 发现 5 |
| `legato` | `makeLegato(subset, overlap, true, false)` | `overlap`：拍，默认 0；PianoRoll 的"重叠连奏"传 `Globals::minNoteLength` | 每个音延长到下一个音 |
| `staccato` | `makeStaccato(subset, length, true, false)` | `length`：拍；PianoRoll 默认传 `minNoteLength × 2`（1/8 拍） | 所有音都设成这个时值（432 起） |
| `retrograde` / `invert_melody` | `retrograde` / `melodicInversion` | — | |
| `invert_chord` | `invertChord(subset, ±getPeriodSize(), true, false)` | `direction`：up / down | 参数传的是**一个周期的大小**，不是半音数（PianoRoll.cpp 1719） |
| `cleanup_overlaps` / `join_adjacent` | `cleanupOverlaps` / `joinAdjacent` | — | |
| `tuplets` | `applyTuplets(subset, n, true, false)` | `n`：1–9 | **同音重复，不是连音**（发现 4） |
| `velocity` | 工具自己实现（发现 8） | 见下 | 公式照抄源码 |

`velocity` 的几种模式（公式来自 SequencerOperations.cpp 1027–1154）：
- `delta`：`withDeltaVelocity(d)`。
- `random`：系数 `factor`（PianoRoll 用 0.1）；`r = (随机数 × 2 − 1) × factor`，`r < 0` 时增量为 `v × r`，否则为 `(1 − v) × r`。
- `fade_out`：系数 `factor`（PianoRoll 用 0.35）；`x = (beat − minBeat) / 跨度 + 0.0001`，新力度 = `v × (1 − (x / √x) × factor)`。
- `set`：所有音设成同一个值。
- 渐变（M4）：从起始力度线性变化到结束力度。
- 最后统一 `changeGroup(before, after, true)`。

- **视图**：切到这条轨道，选中被改的音。
- **坑**：所有函数都假定音符来自同一个序列，不能跨轨道。

#### 2.10 `set_tempo`

- **参数**：`bpm`（16–240，发现 6）。v1 只设整个工程，M4 再加 `bars`。
- **步骤**：`SequencerOperations::setOneTempoForProject(project, bpm, false)`（2683 起）。
- **它会做的事**：
  - 删掉多余的速度轨道；
  - 没有速度轨道就新建一条；
  - 速度轨道只保留 1 个 clip，并挪到 0 拍；
  - 用 `setOneTempoForTrack` 把速度轨道的点设成"工程起点、工程终点"两个，值都是 bpm。
- **坑**：
  - 原来的速度变化会全部丢失（发现 7）。
  - 第二个点放在当时的工程终点；之后再加的内容超出终点时，速度保持最后一个点的值，听起来没有变化，但实现时要确认这一点（第 6 节）。
- **视图**：不切页面。

#### 2.11 `set_key`

- **参数**：`bar`；`root`（例如 "C"、"F#"、"Bb"）；`scale`（别名或音阶名）。
- **别名表**：major → Ionian，minor / natural minor → Aeolian，harmonic minor → Harmonic Minor，melodic minor → Melodic Minor；Dorian、Phrygian、Lydian、Mixolydian、Locrian 按原名。别名之外的，按 `getUnlocalizedName()` 不区分大小写匹配，只在 `getBasePeriod() == 音律周期` 的音阶里找（发现 2）。
- **步骤**：
  1. `root` 换算成 0–11（用 1.3 节的字母表，不带八度）。
  2. 在调号序列里找 beat 完全相等的已有事件：
     - 找到了：`sequence->change(旧事件, 旧事件.withRootKey(key, name).withScale(scale), true)`；
     - 没找到：`sequence->insert(KeySignatureEvent(sequence, scale, beat, key, name).withNewId(), true)`。
  3. 构造函数签名见 KeySignatureEvent.h 34–37；ScriptingPlayground::addKeySignature 也是这么插入的。
- **坑**：`keyName` 可以留空，表示用默认名字（KeySignatureEvent.h 的注释）；用户写了降号（例如 "Bb"）时传进去，界面会显示同样的写法。

#### 2.12 `set_time_signature`

- **参数**：`bar`；`numerator`、`denominator`。
- **步骤**：同 2.11，先找同一拍上的事件：有就 `change(旧, 旧.withNumerator(n).withDenominator(d), true)`，没有就 `insert(TimeSignatureEvent(sequence, beat, n, d).withNewId(), true)`（TimeSignatureEvent.h 47–50）。
- **坑**：改拍号会改变之后所有小节的 beat 位置，所以换算表要在执行后重新生成；工具结果里提醒"之后的小节编号已经变化"。

#### 2.13 `add_marker`

- **参数**：`bar`；`text`；`colour`、`length` 放到 M4。
- **步骤**：`AnnotationsSequence::insert(AnnotationEvent(sequence, beat, text).withNewId(), true)`（AnnotationEvent.h 30–33）。

#### 2.14 `copy_bars`

- **参数**：`tracks`（可选，默认所有钢琴轨道）；`from`（如 `"1-8"`）；`to_bar`；`times`（默认 1）。
- **步骤**：对每条轨道：取范围内的音 → 每复制一次，偏移 Δ = 目标起点 − 源起点 → `withDeltaBeat(Δ).withNewId()` → `insertGroup(..., true)`。和 `duplicateSelection` 的写法相同（SequencerOperations.cpp 2398）。
- **坑**：
  - 目标范围里已有的音不会被删掉，可能和新音重叠；参数里提供 `replace: true` 选项，先清空目标范围。
  - 不复制调号、拍号和段落标记。

#### 2.15 `play` / `stop`

- **play**：`transport.startPlaybackFragment(start, end, loop)`；不给范围时调用 `startPlayback()`（Transport.h 64–66）。
- **stop**：`transport.stopPlayback()`。
- **视图**：`play` 后对当前卷帘调用 `startFollowingPlayhead()`。
- **坑**：渲染期间不能播放（见 3.1）。

#### 2.16 `update_plan`

- 只更新会话里的计划卡片，不碰工程。

#### 2.17 `run_command`

规则见第二部分 5.8。逐项核对的结果：

| 项目 | 核对结果 |
|---|---|
| 命令名转 ID | `CommandIDs::getIdForName(const String&)`（CommandIDs.cpp 25），用 `constexprHash` 匹配；名字写错时返回 0（`None`），要当作错误处理 |
| 可用性判断 | `PianoRoll::canHandleCommand`：复制、剪切、删除、从选区新建轨道、力度增减需要有选区，从选区创建琶音需要至少 3 个音（PianoRoll.cpp）。`PatternRoll::canHandleCommand`：见 PatternRoll.cpp 837 起 |
| 音符组选中 | `PianoRoll::selectEvents` 只能选当前可编辑 clip 里的音符（1.8），所以先要 `setEditableScope` |
| clip 组选中 | 需要新增 `PatternRoll::selectClips(const Array<Clip>&)`，内部对每个 clip 调用 `selectEvent(component, false)`（发现 11） |
| 同步调用 | 直接调用卷帘的 `handleCommandMessage(id)` |
| 后续的异步命令 | PatternRoll 的 `TempoUp1Bpm / TempoDown1Bpm` 在 `shiftTempo` 返回假时，会再 `postCommandMessage(ProjectTempoUp1Bpm)`（PatternRoll.cpp 1062 起） |
| 试听副作用 | `TransposeUp/Down/Octave/Fifth`、`TransposeScaleKey*`、`InvertChord*` 执行后会调用 `previewSelection` |
| 撤销 | 这些命令内部会自己开事务，例如 `transposeNotes(..., true, true, true)`；本轮结束时会合并 |

---

### 3. M3 工具

#### 3.1 `render_audio`

第二部分 5.7 节已经写了大部分内容，这里补充源码细节：

- **新增 `Transport::startRenderRange`**：照着 `startRender` 写（Transport.cpp 355 起）：`fillPlaybackContextAt(startBeat)` 生成上下文，然后把 `context->playbackLoopMode` 设为 true、`context->endBeat` 设为 endBeat，再调用 `renderer->startRendering(target, format, context, 分辨率)`。上下文里的 `totalTimeMs` 是到工程终点的时长（Transport.cpp 1021），只影响进度百分比，不影响在哪里停止。
- **停止条件**：`RendererThread::run` 在 `prevEventTimeStamp >= loopEnd` 或没有下一个事件时停止（RendererThread.cpp）。所以终点多加 1 拍，给尾音留时间。
- **重复调用**：`startRendering` 会先调用 `this->stop()`，所以连续两次调用时，第二次会打断第一次。工具层要保证同一时间只有一个渲染任务。
- **调用前检查**：`transport.isRendering()` 为真时返回"正忙"；先 `stopPlayback()`。
- **等待**：在 worker 线程上每 50ms 查一次 `isRendering()`（发现：渲染线程会 `callFunctionOnMessageThread`，不能在消息线程上等）。
- **转码**：用 `AudioFormatManager::registerBasicFormats()` 读回 WAV → 混成单声道 → 每个声道用 `LagrangeInterpolator` 重采样到 16 kHz → 用 `WavAudioFormat` 写出 16 位文件。
- **撤销**：不需要。

#### 3.2 `set_loop`

- **参数**：`bars`；或者 `off: true`。
- **步骤**：`transport.setPlaybackLoop(start, end)`；关闭用 `disablePlaybackLoop()`（Transport.h 86–88）。
- **坑**：
  - 循环区间不进撤销栈。
  - 用户在卷帘上不播放时按 Esc，会取消循环（RollBase.cpp 1593 起）。

#### 3.3 `edit_timeline_event`

- **参数**：`type`（key / time / marker）；`id`（短 id）或 `bar`；`move_to_bar`、`remove`，以及各类型的新值（调号用 root、scale，拍号用 numerator、denominator，段落标记用 text）。
- **步骤**：
  - 移动：`change(e, e.withBeat(b), true)`；
  - 改值：用 `withRootKey`、`withScale`、`withNumerator`、`withDenominator`、`withDescription`；
  - 删除：`remove(e, true)`。
  - 时间轴上拖动这些事件时调用的也是 `sequence->change(...)`（KeySignatureLargeComponent.cpp 215 等）。
- **坑**：删除第一个拍号后，前面的部分会按默认 4/4 计算。

---

### 4. M4 工具

#### 4.1 `add_clip`

- **参数**：`track`；`at_bar`；`transpose`（可选）。
- **步骤**：`pattern->insert(Clip(pattern, beat, key), true)`。构造函数会生成新 id（Clip.cpp 30–37），并产生 `ClipInsertAction`（Pattern.cpp 164 起）。
- **坑**：
  - clip 的 beat 是相对位置；clip 在界面上从"clip.beat + 序列第一个音"开始画（发现 24）。所以要让 clip 从第 N 小节开始播放，beat 要设成"第 N 小节的起点 − 序列第一个音的 beat"。PatternRoll::addNewClip 就是这么算的（PatternRoll.cpp 292 起）。
  - 新 clip 和已有的 clip 共用一份音符，改其中一个会影响所有实例；要独立修改，先用 `InstanceToUniqueTrack`。

#### 4.2 `move_clips`

- **参数**：`clips`；`to_bar` 或 `delta_bars`。
- **步骤**：`withBeat` / `withDeltaBeat` → `pattern->changeGroup(before, after, true)`。按轨道分组，每组调用一次。

#### 4.3 `update_clips`

- **参数**：`clips`；`transpose`、`volume`、`mute`、`solo`（都可选）。
- **步骤**：`withKey` / `withDeltaKey`、`withVelocity`、`withMute`、`withSolo` → `changeGroup`。
- **坑**：
  - 速度轨道和自动化轨道的 clip 不能独奏（`Clip::canBeSoloed`）；
  - 编排视图里的"音量 ±"命令每次改 1/32（`tuneClips`）。

#### 4.4 `remove_clips`

- **步骤**：`PatternOperations::deleteSelection(Array<Clip>, project, false)`（PatternOperations.cpp 99）。
- **坑**：一条轨道的 clip 全部被删时，会把整条轨道删掉（发现 10），这种情况要走确认流程。

#### 4.5 `set_clip_modifiers` / `apply_clip_modifiers`

- **修饰器类型**（Modifiers/*.h）：
  - 琶音：`ArpeggiationSequenceModifier(arp, speed)`，speed 可选 0.25、0.5、1、2、4（ClipMenu.cpp 479）。
  - 重构：`RefactoringSequenceModifier(type, parameter)`，type 有 MelodicInversion、Retrograde、CleanupOverlaps、JoinAdjacent、ChordInversionUp/Down、InScaleTranspositionUp/Down、SnapToScale、Legato、Staccato、Quantization。其中 ChordInversion 的参数是 ±1–3，InScaleTransposition 是 ±1–7，Staccato 是 1、2、4…64 分之一，Quantization 是 1、2、4、8、16、32（RefactoringSequenceModifier.h 299 起）。
  - 调音：`TuningSequenceModifier`。
- **步骤**：
  - 设置：`pattern->change(clip, clip.withModifiers(列表), true)`；也可以用 `withAppendedModifier`、`withRemovedModifier`、`withUpdatedModifier`、`withShiftedModifier`（Clip.h；ClipMenu.cpp 316–398）。
  - 开关单个修饰器：`withUpdatedModifier(m, m->withEnabledFlag(...))`。
  - 应用：`PatternOperations::applyModifiersStack(clip, false)`：只有一个 clip 时把生成的音写回轨道；有多个 clip 时删掉这个 clip，再新建一条轨道放生成的音（PatternOperations.h 71–76 的注释）。
- **坑**：应用之后轨道结构可能变化（多了一条轨道），工具结果里要写出来。

#### 4.6 `create_automation_track` / `set_automation`

- **新建**：`createAutoTrackTemplate(project, name, cc, instrumentId, outId)` + `perform(new AutomationTrackInsertAction(project, &project, 模板, name))`（ProjectMenu.cpp 201–255）。模板会在工程起点和终点各放一个点：开关类控制器放 1 和 0，其他放 0.5 和 0.5（SequencerOperations.cpp 3065 起）。
- **改点**：`AutomationSequence::insertGroup / removeGroup / changeGroup(..., true)`；点用 `AutomationEvent(sequence, beat, value).withCurvature(c)` 构造（AutomationEvent.h 37–57）。
- **速度点**：用 `withTempoBpm(bpm)`，范围同 2.10。
- **坑**：`changeGroup` 的参数是按值传的数组（AutomationSequence.h 44），和 PianoSequence 的引用参数不同，调用时注意。

#### 4.7 `split_notes` / `merge_notes`

- **切分**：`SequencerOperations::cutNotes(notes, 每个音的切点（相对音符起点的拍数）, false)`（2541 起）；切点必须大于 0 且小于时值，否则跳过。内部写死 `undoable = true`。
- **合并**：`mergeNotes(n1, n2, false)`（2581 起）；两个音必须音高相同、在同一条序列里，合并后力度取平均值。

#### 4.8 `move_notes_to_track`

- 照着 `moveSelection` 的写法自己实现（2506 起）：
  1. 偏移：Δbeat = 源 clip.beat − 目标 clip.beat，Δkey = 源 clip.key − 目标 clip.key；
  2. 从源序列 `removeGroup`；
  3. 新音符 = `withDeltaBeat(Δbeat).withDeltaKey(Δkey).withNewId(目标序列)`，`insertGroup` 到目标序列。

#### 4.9 `transform_notes: scale_time`

- 按比例缩放一组音的时间，这段逻辑原来写在 NoteComponent 的 `startGroupScalingLeft / Right` 里（界面组件）。工具里自己实现：以组的起点为锚点，`新起点 = 锚点 + (起点 − 锚点) × k`，`新时值 = 时值 × k`，然后取整到 1/16 拍 → `changeGroup`。

#### 4.10 `arpeggiate`

- **步骤**：`SequencerOperations::arpeggiate(subset, clip, arp, temperament, keySignaturesSequence, timeSignaturesAggregator, durationMultiplier, randomness, reversed, limitToChord, true, false)`（SequencerOperations.h 61–66）。菜单传的是 `1.0, 0.0, false, false`（PianoRollSelectionMenu.cpp 327）。
- **校验**：至少 3 个音（发现 21）；`arp->isValid()`。
- **坑**：内部先按和弦分组，再生成琶音，会删掉原来的音、插入新的音。

#### 4.11 `rescale`

- **步骤**：`SequencerOperations::rescale(subset, clip, keySignaturesSequence, 目标音阶, true, false)`（1949 起）。
- **坑**：只改落在原调内的音（`doRescaleLogic` 里 `getScaleKey` 返回 −1 的音会被跳过）。

#### 4.12 `add_chords`

- **前提**：把 `ChordCompiler` 抽到 `Source/Core/Midi/ChordCompiler.h/.cpp`（发现 15）。
- **用法**：`parse(记号)` → `isValid()` → `generate(Array<int>&)`。生成的是**相对中央 C 的半音偏移**；命令面板的写法是 `getMiddleC() + 偏移`（`CommandPaletteChordConstructor::previewIfNeeded`）。
- **参数**：`track`；`chords: [{symbol, t, d, v?, octave?}]`。`octave` 默认 4，偏移再加 12 × (octave − 4)。
- **插入**：`insertGroup(..., true)`，不要照搬命令面板里逐个 `insert` 的写法。
- **预设和弦**：也可以用 `Config().getChords()`，按调内级数生成（Chord::Key 是调内级数加升降，Chord.h），实现时对照 `ChordPreviewTool::buildChord`。

#### 4.13 `transpose_project`

- **步骤**：`PatternOperations::transposeProject(project, delta, 本轮的随机 id, false)`（156 起）。
- **坑**：
  - 它会移调所有 clip，并更新所有调号；
  - 它会检查上一个撤销事务的 id 是否等于 `TransposeEntireProject + transactionId`，等于时先撤销再合并移调量。传 `shouldCheckpoint = false` 时，本轮事务的 id 是轮次 id，不会命中这个分支。

#### 4.14 `import_midi`

- **步骤**：`RootNode::importMidi(file)`。它会**新建一个工程**，放进 VCS 节点和编排节点，然后导入（RootNode.cpp 199）。
- **不要用** `ProjectNode::importMidi`：它会先重置当前工程的时间轴（ProjectNode.cpp 619 起）。
- **规则**：新工程会成为当前工程，所以这个工具必须是本轮的最后一个工具（见 4.18）。
- **限制**：路径只允许是用户在对话里给出的文件，或者 Documents 目录下的文件。

#### 4.15 `export_midi`

- **步骤**：`File::createOutputStream()` + `project.exportMidi(stream)`（ProjectNode.cpp 988）。
- **路径**：只允许写到固定的导出目录（例如 `~/Documents/Helio/Exports/`）；文件名由参数给出，并过滤掉路径分隔符。

#### 4.16 `export_audio`

- 和 `render_audio` 共用 `startRenderRange`；格式可选 WAV、FLAC、OGG；默认渲染整个工程。路径规则同 4.15。
- 渲染对话框还会记下 `lastRenderPath`（RenderDialog::dialogApplyAction），这个工具不需要。

#### 4.17 `update_project_info`

- **步骤**：`setFullName`、`setAuthor`、`setDescription`、`setLicense`（ProjectMetadata.h）。
- **坑**：不能撤销；`setFullName` 会重命名工程文件（发现 12）；执行前确认。

#### 4.18 `new_project` / `open_project`

- **新建**：`RootNode::addEmptyProject(name, {})`（RootNode.cpp 179）。它会创建 VCS 节点、做第一次提交、加上编排节点，按 `emptyProject` 模板填内容并保存，最后选中第一条钢琴轨道。然后照 `Workspace::createEmptyProject` 的做法，调用 `getUserProfile().onProjectLocalInfoUpdated(...)` 和 `autosave()`（Workspace.cpp 154 起）。
- **打开**：先在 `findChildrenOfType<ProjectNode>()` 里按路径查是否已经打开，没有再调用 `RootNode::openProject(file)`（发现 20）。
- **轮次规则**：这两个工具会切换当前工程，所以必须是本轮的最后一个工具。执行后本轮结束，后续对话进入新工程的会话。
- **坑**：`emptyProject` 模板本身可能带一条轨道，实现时打开模板文件确认（第 6 节）。

#### 4.19 `vcs_commit`

- **需要新增**：`VersionControlNode` 加一个公共方法 `VersionControl *getVersionControl()`（发现 13）。
- **步骤**：`head.rebuildDiffIfNeeded()` → 取 `head.getDiff()->getItems()` 的数量 n → 构造 `SparseSet<int>`，加入 `Range(0, n)` → `vcs.commit(集合, message)`（VersionControl.h、StageComponent.cpp 236 起）。
- **坑**：没有改动时（`!head.diffHasChanges()`）直接返回"没有可提交的改动"；不能撤销。

#### 4.20 `set_track_time_signature`

- **步骤**：`track->setTimeSignatureOverride(TimeSignatureEvent(...), true, sendNotification)`，会生成 `MidiTrackChangeTimeSignatureAction`（MidiTrackNode.cpp 299 起）。
- **坑**：
  - 拍位置限制在 `[0, 序列长度 − 一小节]` 之间（同一段代码）。
  - 清除覆盖拍号的写法，实现时对照 `TimeSignatureDialog::removeTimeSignature`。

#### 4.21 `update_track` 扩展

- **通道**：`setTrackChannel(ch, true, ...)`，会被限制在 1–16（MidiTrackNode.cpp 145）。
- **颜色**：`setTrackColour(colour, true, ...)`。
- **全部轨道**：逐条调用。

#### 4.22 `set_tempo` 加范围

- 对速度轨道调用 `setOneTempoForTrack(tempoTrack, start, end, bpm, false)`。
- **坑**：它要求传入的必须是速度轨道（2612 起有断言），而且会把这条轨道**重置成只有两个点**。所以"一段范围内设速度"在 v1 的代码里实际做不到：要么新建一条只覆盖这个范围的速度轨道，要么直接用 `set_automation` 改速度轨道的点。建议用后者。

#### 4.23 `add_marker` 扩展

- `AnnotationEvent::withColour`、`withLength`（AnnotationEvent.h 40–42）。

#### 4.24 `run_script`

- **需要新增**：一个不依赖弹窗的 `ScriptEngine::SideEffects` 实现，照抄 ScriptingPlayground.cpp 1232–1390 里的六个方法：`resetProject`、`resetTimeline`、`addKeySignature`、`makePianoTrack`、`findPianoTrackById`、`addNotes`，以及 `fillHostContext`。
- **执行**：`project.getScriptEngine().evaluate(code, sideEffects, false)`，在调用线程上同步执行（发现 14）。
- **限时**：非 playground 模式最长 42 秒，太长了。v1 的做法是在工具层只允许 5 秒：给 ScriptEngine 加一个可设置的上限，或者在 `shouldAbort` 里加一个由 agent 控制的停止标记。
- **坑**：
  - 脚本里的 `project:reset` 会删掉所有轨道，要走确认流程；
  - `makePianoTrack` 遇到同名轨道会先删掉旧的（ScriptingPlayground.cpp 1316 起）；
  - 脚本插入音符时，`addNotes(track, notes, true)` 已经是 undoable 的。

---

### 5. 需要新增或修改的现有代码（汇总）

| 位置 | 改动 | 给哪个工具用 |
|---|---|---|
| `Source/Core/Agent/NoteSubset.h` | 新增（1.5） | transform_notes 等 |
| 新的"无占位音轨道模板"函数 | 从 ScriptingPlayground.cpp 的 `makePianoTrackTemplate` 抽到公共位置 | create_track、run_script |
| `Transport.h/.cpp` | 新增 `startRenderRange` | render_audio、export_audio |
| `PatternRoll.h/.cpp` | 新增 `selectClips(const Array<Clip>&)` | run_command（clip 组） |
| `VersionControlNode.h` | 新增 `getVersionControl()` | vcs_commit |
| `ChordCompiler` | 从 `CommandPaletteChordConstructor.cpp` 抽成独立文件 | add_chords |
| `ScriptEngine` | 可设置执行时间上限，或者支持外部停止标记 | run_script |
| 无弹窗的 `SideEffects` 实现 | 新增 | run_script |

另外，第二部分第 7 节列出的 App、MainLayout、Headline、CommandIDs、hotkeySchemes.json、SerializationKeys、translations.json、Helio.jucer 这些改动不变。

---

### 6. 只能在实现时通过运行来确认的点

1. `setOneTempoForProject` 设置之后，再加超出原终点的内容时，速度是否保持最后一个点的值（2.10）。
2. 渲染范围的终点多加 1 拍，能不能完整保留尾音（3.1）。
3. `emptyProject` 模板里有没有自带轨道（4.18）。
4. `TimeSignatureDialog::removeTimeSignature` 清除轨道覆盖拍号的具体写法（4.20）。
5. `ChordCompiler::generate` 对 `Am7/G` 这类带低音的记号，生成的偏移是否包含低音，以及它的八度位置（4.12）。
6. 各个命令执行后，`ProjectListener` 回调和 `previewSelection` 的先后顺序。这会影响 ChangeRecorder 汇总改动的时机（2.17）。
7. 在 Mac 上反复重新签名时，钥匙串授权框出现的频率（第二部分第 6 节）。

---

## 附录　关键文件索引


| 位置 | 内容 |
|---|---|
| `Source/Core/App.cpp` | MainWindow、App 启动和退出、`showModalComponent`、`recreateLayout` |
| `Source/UI/MainLayout.cpp` | 页面切换、提示、快捷键分发、`broadcastCommandMessage` |
| `Source/UI/Common/CommandIDs.h/.cpp` | 全部命令 ID、按名字查 ID |
| `Source/UI/Common/ComponentIDs.h` | 接收命令的组件 ID |
| `Resources/hotkeySchemes.json` | 快捷键和接收组件的对应关系 |
| `Source/Core/Configuration/Resources/Models/HotkeyScheme.cpp` | 按键到命令的分发逻辑 |
| `Source/Core/CommandPalette/` | 命令面板的数据，包括可用命令列表、和弦解析器 |
| `Source/UI/Sequencer/SequencerLayout.cpp` | 编辑页布局、导入导出、渲染 |
| `Source/UI/Sequencer/RollBase.h/.cpp` | 卷帘共用：缩放、选区、播放头、通用命令 |
| `Source/UI/Sequencer/PianoRoll/PianoRoll.h/.cpp` | 钢琴卷帘：选音符、加音符、编辑命令 |
| `Source/UI/Sequencer/PatternRoll/PatternRoll.h/.cpp` | 编排视图 |
| `Source/UI/Sequencer/Helpers/SequencerOperations.h/.cpp` | 音符级音乐操作 |
| `Source/UI/Sequencer/Helpers/PatternOperations.h/.cpp` | clip 级操作 |
| `Source/UI/Dialogs/` | 所有模态对话框 |
| `Source/UI/Popups/ScriptingPlayground.cpp` | 脚本编辑器和 SideEffects 实现 |
| `Source/Core/Scripting/ScriptEngine.cpp` | 脚本内置函数 |
| `Source/Core/Tree/ProjectNode.h/.cpp` | 工程根对象：撤销、可编辑范围、页面 |
| `Source/Core/Tree/ProjectListener.h` | 工程变化事件 |
| `Source/Core/Tree/RootNode.h` | 不经过文件框新建和打开工程 |
| `Source/Core/Midi/Sequences/PianoSequence.h`、`Events/Note.h` | 音符数据和批量修改 |
| `Source/Core/Audio/Transport/Transport.h` | 播放、循环、试听、渲染 |
| `Source/Core/Undo/UndoStack.h` | 撤销事务 |
| `Source/Core/VCS/VersionControl.h` | 内置版本控制 |
| `Source/Common.h` | 全局常量：拍、tick、默认速度、侧栏宽度 |
| `Projects/Projucer/Helio.jucer` | 工程定义；新加的文件要登记在这里 |
| `Projects/macOS/Helio.xcodeproj`、`App.entitlements` | Mac 构建 |
