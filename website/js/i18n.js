/* Bilingual support (EN / PT-BR).
   The HTML carries English text as the default. Elements marked with
   data-i18n="key" get replaced by the active language; data-i18n-attr
   maps attributes, e.g. data-i18n-attr="title:key;aria-label:key2". */
(() => {
  const STORE_KEY = "marae-lang";

  const dict = {
    en: {
      "nav.examples": "Examples",
      "nav.features": "Features",
      "nav.scripting": "Scripting",
      "nav.downloads": "Downloads",
      "nav.license": "License",
      "nav.github": "GitHub",

      "ver.current": "v0.1.0 alpha",

      "hero.kicker": "C++ game engine with an integrated editor",
      "hero.title": "Build 2D and 3D games<br>in one editor.",
      "hero.lead": "Marae is a C++20 engine with a scene editor, OpenGL rendering (Vulkan experimental), physics, lighting, audio and animation. Script your game in C# or in Liodas, a small embedded language.",
      "hero.cta.download": "Download the engine",
      "hero.cta.play": "Play the 3D demo",
      "hero.note": "Version v0.1.0 alpha. Windows x64 and Linux x64 preview builds. Source builds with CMake.",

      "fact.1.v": "v0.1.0 alpha",
      "fact.1.l": "Windows and Linux preview",
      "fact.2.v": "C# + Liodas",
      "fact.2.l": "Scripting languages",
      "fact.3.v": "Source-available",
      "fact.3.l": "Personal-use license",

      "examples.kicker": "Playable right now",
      "examples.title": "Two games, both in your browser.",
      "examples.lead": "These are real Marae projects. The 3D one runs here as a browser build of the same scene you get in the editor.",
      "ex.parkour.tag": "3D · full project included",
      "ex.parkour.title": "Parkour 3D — Skyline Protocol",
      "ex.parkour.desc": "Five stages, ten collectibles, checkpoints, a dash move and a rotating hazard. The complete project folder, with its C# scripts, textures and sounds, is available to download.",
      "ex.parkour.play": "Play Parkour 3D",
      "ex.parkour.project": "Download the Marae project (.zip)",
      "ex.flappy.tag": "2D · quick look",
      "ex.flappy.title": "Flappy Bird",
      "ex.flappy.desc": "A short 2D project used to test input, sprites and the game loop. Tap or press Space to fly.",
      "ex.flappy.play": "Play Flappy Bird",

      "features.kicker": "What is inside",
      "features.title": "The engine, subsystem by subsystem.",
      "features.lead": "Everything below is in the repository. Some parts are more finished than others — the project is under active development.",
      "feat.1.t": "Editor",
      "feat.1.d": "Hierarchy, inspector, viewport with transform gizmos, undo and redo, prefabs and a scene manager for 2D and 3D scenes.",
      "feat.2.t": "Rendering",
      "feat.2.d": "OpenGL renderer with PBR materials, shadows, post-processing and sky. A Vulkan path is experimental and can fall back to OpenGL.",
      "feat.3.t": "Scripting",
      "feat.3.d": "C# through .NET, plus Liodas, a small scripting language embedded in the engine and exposed through the same API.",
      "feat.4.t": "Physics and navigation",
      "feat.4.d": "Rigid bodies, colliders, a navigation system and a voxel world for block-based scenes.",
      "feat.5.t": "Audio",
      "feat.5.d": "miniaudio playback with mixers, groups, environment reverb and acoustic zones.",
      "feat.6.t": "Animation and UI",
      "feat.6.d": "Animation components and a UI renderer with an input bridge for building in-game interfaces.",
      "feat.7.t": "Web export",
      "feat.7.d": "Export a scene to a browser runtime, which is how the two demos on this page run.",
      "feat.8.t": "Local AI over MCP",
      "feat.8.d": "An optional MCP server lets AI clients inspect scenes and edit entities and scripts, scoped to one project and written with backups.",

      "script.kicker": "Two languages",
      "script.title": "C# for structure, Liodas for speed.",
      "script.lead": "Both languages talk to the same engine API. A script is attached to an entity and receives update callbacks, exactly like a component.",
      "script.csharp.title": "C# — full .NET runtime",
      "script.csharp.d": "The scripting runtime loads compiled assemblies and gives scripts access to transforms, input, time, audio, UI and events.",
      "script.liodas.title": "Liodas — small and embedded",
      "script.liodas.d": "A compact language with its own VM inside the engine. Good for quick behaviour, prototypes and scripting without a build step. The same script can also be written in Liodas.",
      "script.docs": "Read the Liodas reference",

      "build.kicker": "Build it yourself",
      "build.title": "CMake on Windows and Linux.",
      "build.lead": "The repository ships a CMake build for both platforms, so an IDE can configure and compile without touching the Visual Studio project.",
      "build.cmake.note": "Presets are included: windows-vs, windows-ninja, linux-ninja and linux-makefiles.",
      "build.win.title": "Windows",
      "build.win.d": "Visual Studio 2022/2026 with the C++ workload, or Ninja from a Developer prompt.",
      "build.linux.title": "Linux",
      "build.linux.d": "Needs a C++20 compiler, OpenGL and GLFW development packages, plus zenity or kdialog for the file dialogs.",
      "build.msbuild": "The Visual Studio solution (MaraeEngine.slnx) is still supported. Build MaraeEngine.Scripting afterwards so its output lands in ScriptRuntime/.",

      "dl.kicker": "Downloads",
      "dl.title": "Files.",
      "dl.lead": "Start with the full source and build it with CMake, or grab the prebuilt Windows or Linux editor if you only want to run it.",
      "dl.win.title": "Windows x64",
      "dl.win.desc": "Prebuilt portable editor, v0.1.0 alpha (2026.11.30 build). It is a binary only and does not include the source. Requires the Visual C++ x64 Redistributable and the .NET 8 runtime for C# scripts.",
      "dl.win.primary": "MaraeEngine-Windows-x64-Portable.zip",
      "dl.win.console": "Console build for logs (ZIP)",
      "dl.linux.title": "Linux x64",
      "dl.linux.desc": "Prebuilt portable editor, v0.1.0 alpha (2026.12.17 build). Needs OpenGL 3.3 and zenity or kdialog for the file dialogs; the .NET 8 runtime is optional, for C# scripts.",
      "dl.linux.action": "MaraeEngine-Linux-x64-Portable.tar.gz",
      "dl.linux.source": "Or build from source (CMake)",
      "dl.source.title": "Engine source code",
      "dl.source.desc": "The complete engine: Core, Renderer, Editor, Scene, Engine, the C# scripting runtime and the third-party dependencies. Build it with CMake on Windows or Linux.",
      "dl.source.action": "Download source ZIP",
      "dl.note": "All releases are on the GitHub releases page.",

      "lic.kicker": "License",
      "lic.title": "Source-available, not open source.",
      "lic.lead": "New copies of the source are under the Marae Engine Personal-Use Source License v1.0. You may study, modify and share the source for personal, non-commercial use. Commercial use of the engine or a modified engine is not granted, and derivatives must drop the Marae name and branding.",
      "lic.games": "Games you make are yours. You may publish and sell a game built with an official, unmodified release, and no royalty is charged. Copies distributed earlier under the MIT License stay under MIT.",
      "lic.link.license": "Read the license",
      "lic.link.terms": "Terms of use (v1.5)",
      "lic.link.third": "Third-party notices",

      "footer.note": "Marae Engine — a personal project, built in the open.",
      "footer.top": "Back to top"
    },

    pt: {
      "nav.examples": "Exemplos",
      "nav.features": "Recursos",
      "nav.scripting": "Scripting",
      "nav.downloads": "Downloads",
      "nav.license": "Licença",
      "nav.github": "GitHub",

      "ver.current": "v0.1.0 alpha",

      "hero.kicker": "Engine de jogos em C++ com editor integrado",
      "hero.title": "Crie jogos 2D e 3D<br>em um só editor.",
      "hero.lead": "A Marae é uma engine em C++20 com editor de cenas, renderização OpenGL (Vulkan experimental), física, iluminação, áudio e animação. Escreva os scripts do jogo em C# ou em Liodas, uma linguagem pequena embutida na engine.",
      "hero.cta.download": "Baixar a engine",
      "hero.cta.play": "Jogar o exemplo 3D",
      "hero.note": "Versão v0.1.0 alpha. Builds de prévia para Windows x64 e Linux x64. O código-fonte compila com CMake.",

      "fact.1.v": "v0.1.0 alpha",
      "fact.1.l": "Prévia (Windows e Linux)",
      "fact.2.v": "C# + Liodas",
      "fact.2.l": "Linguagens de script",
      "fact.3.v": "Código disponível",
      "fact.3.l": "Licença de uso pessoal",

      "examples.kicker": "Para jogar agora",
      "examples.title": "Dois jogos, os dois no navegador.",
      "examples.lead": "São projetos reais feitos na Marae. O 3D roda aqui como uma compilação web da mesma cena que você abre no editor.",
      "ex.parkour.tag": "3D · projeto completo incluso",
      "ex.parkour.title": "Parkour 3D — Skyline Protocol",
      "ex.parkour.desc": "Cinco fases, dez núcleos, checkpoints, um dash e um obstáculo giratório. A pasta completa do projeto, com os scripts C#, texturas e sons, está disponível para baixar.",
      "ex.parkour.play": "Jogar Parkour 3D",
      "ex.parkour.project": "Baixar o projeto da Marae (.zip)",
      "ex.flappy.tag": "2D · demonstração rápida",
      "ex.flappy.title": "Flappy Bird",
      "ex.flappy.desc": "Um projeto 2D curto, usado para testar entrada, sprites e o game loop. Toque na tela ou aperte Espaço para voar.",
      "ex.flappy.play": "Jogar Flappy Bird",

      "features.kicker": "O que tem dentro",
      "features.title": "A engine, sistema por sistema.",
      "features.lead": "Tudo abaixo está no repositório. Algumas partes estão mais prontas que outras — o projeto está em desenvolvimento.",
      "feat.1.t": "Editor",
      "feat.1.d": "Hierarquia, inspetor, viewport com gizmos de transformação, desfazer e refazer, prefabs e gerenciador de cenas 2D e 3D.",
      "feat.2.t": "Renderização",
      "feat.2.d": "Renderizador OpenGL com materiais PBR, sombras, pós-processamento e céu. O caminho Vulkan é experimental e pode voltar para OpenGL.",
      "feat.3.t": "Scripting",
      "feat.3.d": "C# via .NET, além do Liodas, uma linguagem de script pequena embutida na engine e exposta pela mesma API.",
      "feat.4.t": "Física e navegação",
      "feat.4.d": "Corpos rígidos, colisores, sistema de navegação e um mundo voxel para cenas em blocos.",
      "feat.5.t": "Áudio",
      "feat.5.d": "Reprodução com miniaudio, mixers, grupos, reverb de ambiente e zonas acústicas.",
      "feat.6.t": "Animação e UI",
      "feat.6.d": "Componentes de animação e um renderizador de UI com ponte de entrada para criar interfaces dentro do jogo.",
      "feat.7.t": "Exportação para web",
      "feat.7.d": "Exporte uma cena para o runtime de navegador, que é como as duas demos desta página rodam.",
      "feat.8.t": "IA local via MCP",
      "feat.8.d": "Um servidor MCP opcional permite que clientes de IA inspecionem cenas e editem entidades e scripts, limitado a um projeto e gravando com backup.",

      "script.kicker": "Duas linguagens",
      "script.title": "C# para estrutura, Liodas para velocidade.",
      "script.lead": "As duas linguagens falam com a mesma API da engine. Um script é ligado a uma entidade e recebe callbacks de atualização, igual a um componente.",
      "script.csharp.title": "C# — runtime .NET completo",
      "script.csharp.d": "O runtime de scripts carrega assemblies compilados e dá aos scripts acesso a transform, input, tempo, áudio, UI e eventos.",
      "script.liodas.title": "Liodas — pequeno e embutido",
      "script.liodas.d": "Uma linguagem compacta, com VM própria dentro da engine. Boa para comportamento rápido, protótipos e scripts sem etapa de compilação. O mesmo script também pode ser escrito em Liodas.",
      "script.docs": "Ler a referência do Liodas",

      "build.kicker": "Compile você mesmo",
      "build.title": "CMake no Windows e no Linux.",
      "build.lead": "O repositório traz um build CMake para as duas plataformas, então a IDE consegue configurar e compilar sem depender do projeto do Visual Studio.",
      "build.cmake.note": "Os presets já vêm juntos: windows-vs, windows-ninja, linux-ninja e linux-makefiles.",
      "build.win.title": "Windows",
      "build.win.d": "Visual Studio 2022/2026 com a carga de trabalho C++, ou Ninja a partir de um prompt de desenvolvedor.",
      "build.linux.title": "Linux",
      "build.linux.d": "Precisa de compilador C++20, pacotes de desenvolvimento do OpenGL e do GLFW, além de zenity ou kdialog para as caixas de diálogo.",
      "build.msbuild": "A solução do Visual Studio (MaraeEngine.slnx) continua funcionando. Compile o MaraeEngine.Scripting depois, para a saída cair em ScriptRuntime/.",

      "dl.kicker": "Downloads",
      "dl.title": "Arquivos.",
      "dl.lead": "Comece pelo código-fonte completo e compile com CMake, ou baixe o editor pronto para Windows ou Linux se você só quer executá-lo.",
      "dl.win.title": "Windows x64",
      "dl.win.desc": "Editor portátil pré-compilado, v0.1.0 alpha (build 2026.11.30). É apenas binário e não inclui o código-fonte. Requer o Visual C++ Redistributable x64 e o runtime .NET 8 para scripts em C#.",
      "dl.win.primary": "MaraeEngine-Windows-x64-Portable.zip",
      "dl.win.console": "Build com console para logs (ZIP)",
      "dl.linux.title": "Linux x64",
      "dl.linux.desc": "Editor portátil pré-compilado, v0.1.0 alpha (build 2026.12.17). Precisa de OpenGL 3.3 e de zenity ou kdialog para as caixas de diálogo; o runtime .NET 8 é opcional, para scripts em C#.",
      "dl.linux.action": "MaraeEngine-Linux-x64-Portable.tar.gz",
      "dl.linux.source": "Ou compile do código-fonte (CMake)",
      "dl.source.title": "Código-fonte da engine",
      "dl.source.desc": "A engine completa: Core, Renderer, Editor, Scene, Engine, o runtime de scripts em C# e as dependências de terceiros. Compile com CMake no Windows ou Linux.",
      "dl.source.action": "Baixar o ZIP do código-fonte",
      "dl.note": "Todas as versões ficam na página de releases do GitHub.",

      "lic.kicker": "Licença",
      "lic.title": "Código disponível, não é open source.",
      "lic.lead": "As cópias novas do código seguem a Marae Engine Personal-Use Source License v1.0. Você pode estudar, modificar e compartilhar o código para uso pessoal e não comercial. O uso comercial da engine ou de uma engine modificada não é concedido, e derivados precisam abandonar o nome e a identidade visual da Marae.",
      "lic.games": "Os jogos que você faz são seus. Você pode publicar e vender um jogo feito com uma versão oficial e não modificada, sem pagar royalties. As cópias distribuídas antes, sob a licença MIT, continuam sob MIT.",
      "lic.link.license": "Ler a licença",
      "lic.link.terms": "Termos de uso (v1.5)",
      "lic.link.third": "Avisos de terceiros",

      "footer.note": "Marae Engine — um projeto pessoal, feito à vista de todos.",
      "footer.top": "Voltar ao topo"
    }
  };

  const applyLang = (lang) => {
    const table = dict[lang] || dict.en;
    document.documentElement.lang = lang === "pt" ? "pt-BR" : "en";

    document.querySelectorAll("[data-i18n]").forEach((el) => {
      const value = table[el.getAttribute("data-i18n")];
      if (value != null) el.innerHTML = value;
    });

    document.querySelectorAll("[data-i18n-attr]").forEach((el) => {
      el.getAttribute("data-i18n-attr").split(";").forEach((pair) => {
        const [attr, key] = pair.split(":");
        if (!attr || !key) return;
        const value = table[key.trim()];
        if (value != null) el.setAttribute(attr.trim(), value);
      });
    });

    document.querySelectorAll("[data-lang-option]").forEach((btn) => {
      btn.setAttribute("aria-pressed", String(btn.getAttribute("data-lang-option") === lang));
    });
  };

  const setLang = (lang) => {
    try { localStorage.setItem(STORE_KEY, lang); } catch (e) { /* storage blocked */ }
    applyLang(lang);
  };

  const stored = (() => {
    try { return localStorage.getItem(STORE_KEY); } catch (e) { return null; }
  })();
  const initial = stored || ((navigator.language || "en").toLowerCase().startsWith("pt") ? "pt" : "en");

  document.addEventListener("DOMContentLoaded", () => {
    applyLang(initial);
    document.querySelectorAll("[data-lang-option]").forEach((btn) => {
      btn.addEventListener("click", () => setLang(btn.getAttribute("data-lang-option")));
    });
  });

  window.maraeSetLang = setLang;
})();
