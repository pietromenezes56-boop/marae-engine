# Marae Engine — Liodas

Liodas é a **segunda linguagem de scripting** da Marae Engine. É um fork da linguagem [Wren](https://wren.io) — leve, interpretada e com sintaxe parecida com JavaScript/GDScript — embutida diretamente no editor e no runtime da engine.

O script é um **componente da entidade**, exatamente como um script C#. Você escreve um arquivo `.liodas`, anexa ao `ScriptComponent` da entidade e a engine chama seus callbacks a cada frame.

## Liodas vs C# — qual usar?

| | **C#** | **Liodas** |
|---|---|---|
| Compilação | Sim (compilador .NET embarcado) | Não — interpretado na hora |
| Iteração | Mais lenta (recompila) | Instantânea (edita e dá Play) |
| API da engine | Completa e tipada | Ampla via módulo `marae` |
| Performance | Melhor em cenas grandes | Boa para lógica simples; evite em loops pesados por frame |
| Curva de aprendizado | C#/Unity-like | Sintaxe simples, parecida com JS |
| Ideal para | Jogos completos, projetos sérios | Protótipos, UI, lógica casual, mods |

**Regra prática:** comece com Liodas para prototipar e migrar para C# quando o projeto crescer ou precisar de performance.

### Quando escolher cada uma

**Escolha Liodas quando:**

- Está prototipando gameplay e quer iterar rápido (edita → Play, sem esperar compilação).
- O script é simples: movimento, animação de UI, lógica de coleta, efeitos visuais.
- Quer scripts curtos e legíveis para level design ou mods.
- O projeto é pequeno/médio e o custo de interpretado não aparece.

**Escolha C# quando:**

- O projeto é um jogo completo que vai para release.
- Precisa de performance: muitas entidades, IA complexa, pathfinding real, geração procedural pesada.
- Quer a API mais completa e tipada (compilador aponta erros antes de rodar).
- Vai trabalhar em equipe — C# tem melhor tooling (autocomplete, debugger, testes).

**Pode misturar?** Sim — uma cena pode ter entidades com scripts `.cs` e outras com `.liodas` ao mesmo tempo. O ideal é não misturar dentro da mesma entidade.

## Criando um script Liodas no editor

1. Selecione a entidade na hierarquia.
2. No **Inspector**, seção **Script**:
   - Clique em **"Criar script"** — um modal oferece **C#** e **Liodas**, cada um com a descrição e botões **VS Code** / **Editor Interno**.
   - Ou arraste um arquivo `.liodas` da aba **Assets** para a área de drop do componente.
3. O arquivo é criado em `Assets/Scripts/<NomeDaEntidade>.liodas` (ou `Scripts/` em projetos antigos) e já fica vinculado à entidade.

Também é possível criar pelo menu de **Adicionar Componente** (hierarquia ou inspector): **"Novo script Liodas"**, ou pelo botão **"Novo script Liodas"** no topo do Asset Browser.

Para **editar** um `.liodas` existente: dê **duplo clique** no arquivo no Asset Browser, use o botão **"Editor Interno"** no Inspector, ou abra pelo VS Code. O editor interno funciona para `.liodas` e `.cs`, com realce de sintaxe e diagnósticos automáticos para as duas linguagens.

## Estrutura do script

Um script Liodas de entidade é um **módulo** que declara variáveis de nível de módulo. Os callbacks são lambdas `fn`:

```liodas
import "marae" for Engine

// Variáveis do script (persistem entre frames)
var speed = 4.0
var score = 0

// Chamado uma vez quando o Play começa
var onStart = fn() {
  Engine.log("Personagem pronto!")
}

// Chamado a cada frame. dt = delta time em segundos
var onUpdate = fn(dt) {
  var pos = Engine.getPosition(Engine.entityId)
  Engine.setPosition(Engine.entityId, pos[0], pos[1] + speed * dt, pos[2])
}

// Chamado no passo fixo de física
var onFixedUpdate = fn(dt) { }

// Colisões — otherEntityId é o id da outra entidade
var onCollisionEnter = fn(otherEntityId) { }
var onCollisionStay  = fn(otherEntityId) { }
var onCollisionExit  = fn(otherEntityId) { }

// Chamado quando a entidade é destruída
var onDestroy = fn() { }
```

### Variáveis injetadas pela engine

- `entityId` — id numérico da entidade dona do script (use com `Engine.*`).
- Campos serializados do Inspector — se a entidade tem campos `[SerializedField]`/valores serializados no `ScriptComponent`, eles aparecem como `var <nome>` no topo do módulo.

Implemente apenas os callbacks que precisar — os ausentes são ignorados.

## API do módulo `marae`

Importe com `import "marae" for Engine`. Todas as funções estão na foreign class `Engine`.

### Log / tempo / cena

```liodas
Engine.log("mensagem")          // imprime no console do editor
Engine.time                    // tempo total acumulado (segundos)
Engine.deltaTime               // dt do frame atual
Engine.entityId                // id desta entidade
Engine.entityCount()           // quantidade de entidades na cena
```

### Transform

```liodas
Engine.getPosition(id)         // -> [x, y, z]
Engine.setPosition(id, x, y, z)  // -> true/false
Engine.getEuler(id)            // -> [pitch, yaw, roll] em graus
Engine.setEuler(id, x, y, z)
Engine.getScale(id)            // -> [x, y, z]
Engine.setScale(id, x, y, z)
Engine.getActive(id)           // -> bool
Engine.setActive(id, active)   // ativa/desativa a entidade
Engine.getName(id)             // -> string
Engine.setName(id, "Novo")     // -> true/false
Engine.getTag(id)              // -> string
Engine.setTag(id, "Inimigo")   // -> true/false
```

### Movimento e orientação

```liodas
// Desloca a entidade no espaço local (a rotação atual é aplicada).
Engine.translate(id, dx, dy, dz)     // -> true/false

// Rotação acumulada em GRAUS (mesma convenção de setEuler/Inspector).
Engine.rotate(id, rx, ry, rz)        // -> true/false

// Orienta o eixo +Z local da entidade para o ponto alvo.
Engine.lookAt(id, x, y, z)           // -> true/false

// Direções locais da entidade no mundo -> [x, y, z]
Engine.getForward(id)
Engine.getRight(id)
Engine.getUp(id)
```

### Busca e hierarquia

```liodas
// Busca por nome ou tag (0 se não encontrar).
var player = Engine.findByName("Player")
var enemy  = Engine.findByTag("Enemy")

// Todos os ids com uma tag -> [id, id, ...]
var inimigos = Engine.findAllByTag("Enemy")

// Hierarquia
Engine.getParent(id)           // -> parentId (0 = sem pai)
Engine.getChildCount(id)       // -> número de filhos diretos
Engine.getChild(id, index)     // -> childId (0 se índice inválido)
Engine.getChildren(id)         // -> [id, id, ...]
Engine.setParent(childId, parentId)  // -> true/false (rejeita ciclos)
```

### Física

```liodas
Engine.getVelocity(id)         // -> [x, y, z]
Engine.setVelocity(id, x, y, z)
Engine.addVelocity(id, x, y, z)
Engine.getMass(id)
Engine.setMass(id, mass)
Engine.getUseGravity(id)
Engine.setUseGravity(id, true/false)

// Raycast contra colliders. Retorna lista plana de 8 elementos
// [id, px, py, pz, nx, ny, nz, distancia] do hit mais próximo, ou []
var hit = Engine.raycast(ox, oy, oz, dx, dy, dz, maxDist)
if (hit.count == 8) {
  var alvoId = hit[0]
  var px     = hit[1]
  var dist   = hit[7]
}
```

### Propriedades genéricas (`getProp`/`setProp`/`getProps`)

Acesso unificado a dezenas de campos por nome — o jeito mais poderoso de manipular componentes sem funções dedicadas:

```liodas
Engine.getProp(id, "name")            // string
Engine.getProp(id, "active")          // bool
Engine.getProp(id, "position")        // [x, y, z]
Engine.setProp(id, "mass", 2.5)       // -> bool
Engine.getProps(id)                   // map com todas as propriedades
```

Grupos suportados (use `grupo.campo` como nome):

- **Física:** `velocity`, `mass`, `useGravity`, `isStatic`, `isTrigger`, `restitution`, `friction`, `physicsEnabled`, `colliderEnabled`, `collider`, `physicsLayer`, `collisionMask`, `continuousCollision`, `freezeRotation`
- **Luz** (`light.`): `enabled`, `type`, `color`, `intensity`, `range`, `innerAngle`, `outerAngle`, `castShadows`, `temperature`
- **UI 2D** (`ui.`): `enabled`, `type`, `text`, `x`, `y`, `width`, `height`, `value`, `minValue`, `maxValue`, `checked`, `fontSize`, `textColor`, `bgColor`, `fillColor`, `visible`, `hovered`, `pressed`, `focused`
- **Câmera** (`cam.`): `enabled`, `orthographic`, `fov`, `near`, `far`, `orthoSize`
- **Partículas** (`fx.`): `enabled`, `rate`, `lifetime`, `speed`, `startSize`, `endSize`, `maxParticles`, `burst`, `glow`, `spread`, `drag`, `startColor`, `endColor`

### Criação de entidades

```liodas
var id = Engine.spawn("Cube", 0.0, 1.0, 0.0)   // cria primitiva por tipo
Engine.createEntity()                          // entidade vazia
var clone = Engine.instantiate(id)             // clona a entidade (e componentes) -> novo id
Engine.setParent(childId, parentId)
```

Tipos de `spawn`: `Cube`, `Sphere`, `Cylinder`, `Cone`, `Torus`, `Capsule`, `Plane`, `Wedge`, `Triangle`, `Quad`, `Sprite`, `Sprite2D`.

### Luz

```liodas
// O segundo argumento é um código numérico do tipo de luz:
//   0 = Point, 1 = Spot, 2 = Directional, 3 = Area
Engine.enableLight(id, 0)
Engine.disableLight(id)
Engine.setLightColor(id, r, g, b)
Engine.setLightIntensity(id, intensity)
Engine.setLightRange(id, range)
```

### Partículas

```liodas
Engine.enableParticles(id)
Engine.disableParticles(id)
Engine.setParticleRate(id, rate)
Engine.burstParticles(id, count)       // explosão única de N partículas
```

### UI 2D

```liodas
Engine.enableUI(id, "Text")            // tipos: Text, Button, Image, Slider...
Engine.disableUI(id)
Engine.uiSetText(id, "Pontos: 10")
Engine.uiSetPosition(id, x, y)
Engine.uiSetSize(id, w, h)
Engine.uiSetColor(id, r, g, b, a)
Engine.uiSetValue(id, 0.5)             // sliders/progress
```

### Input

```liodas
Engine.inputAction("Jump")        // ação segurando? (nomes do InputMap do projeto)
Engine.inputActionDown("Jump")    // pressionou neste frame?
Engine.inputActionUp("Jump")      // soltou neste frame?
Engine.inputAxis("Horizontal")    // eixo -1..1
```

### Áudio

```liodas
var voice = Engine.playSound("sfx/hit.wav", 1.0, 1.0)   // (path, volume, pitch) -> voiceId
var voice3d = Engine.playSoundAt(id, "sfx/hit.wav", 1.0, 1.0)  // posicional
Engine.stopSound(voice)
Engine.setMasterVolume(0.8)
Engine.setGroupVolume("Music", 0.5)
```

### Animação

```liodas
Engine.animPlay(id)
Engine.animPause(id)
Engine.animStop(id)
Engine.animSetSpeed(id, 2.0)
Engine.animIsPlaying(id)           // -> bool
```

### Navegação

```liodas
Engine.findPath(sx, sy, sz, dx, dy, dz)   // -> string de rota (placeholder linear)
```

### Destruição

```liodas
Engine.destroy(id)            // remove a entidade da cena
Engine.destroyHierarchy(id)   // remove a entidade e toda a sua descendência
```

## Sintaxe Liodas em 5 minutos

Liodas é um fork de [Wren](https://wren.io) — linguagem de scripting embarcada, sem compilação. Tudo que você precisa para scripts de jogo:

```liodas
// Variáveis — 'var' declara, números são double, strings usam aspas
var speed = 4.0
var name = "Player"

// Funções são lambdas atribuídas a var
var double = fn(x) { return x * 2 }
var greet  = fn(n) { Engine.log("Olá %(n)!") }   // %(expr) interpola na string

// Operadores comuns
var ok = (speed > 3) && (name != "Bot") || false
var n  = (9 / 2).floor        // métodos numéricos: .floor .ceil .sqrt .sin .cos .abs .round

// Atribuição composta — atalho para 'x = x <op> y'
speed += 1            // speed = speed + 1
speed -= 1            // speed = speed - 1
speed *= 2            // speed = speed * 2
speed /= 2            // speed = speed / 2
speed %= 3            // speed = speed % 3 (resto)
// Funciona também em fields e propriedades: '_hp += 10', 'enemy.hp -= 5'
// (Não suportado em subscripts: use 'list[0] = list[0] + 1'.)

// Listas — 0-indexadas
var pos = [1.0, 2.0, 3.0]
Engine.log(pos[1])            // 2.0
pos.add(4.0)                  // adiciona ao final
var count = pos.count         // tamanho

// Maps (dicionários)
var stats = {"hp": 100, "mp": 50}
Engine.log(stats["hp"])

// Condicionais e loops
if (speed > 5) {
  Engine.log("rápido")
} else {
  Engine.log("devagar")
}
for (i in 1..10) { Engine.log(i) }        // range inclusivo
while (speed > 0) { speed = speed - 1 }

// Classes (opcional — para organizar lógica pura)
class Vec {
  construct new(x, y) { _x = x; _y = y }
  mag { _x * _x + _y * _y }
}
```

Regras importantes:

- **Sem ponto-e-vírgula obrigatório**, mas `return` é necessário para sair de função com valor.
- **Interpolação de string**: `%(expressão)` dentro de aspas — não use `${}`.
- **Comentários**: `//` linha única e `/* */` bloco.
- **Módulos**: `import "nome" for Alias` — `marae` é o módulo nativo da engine; outros `.liodas` do projeto também podem ser importados.
- Scripts de entidade **não usam classes** — o arquivo inteiro é um módulo cujas `var onStart/onUpdate/...` são callbacks.

## Imports entre scripts

Scripts `.liodas` podem importar outros módulos Liodas. O caminho é resolvido a partir da raiz do projeto, `Assets/`, `Scripts/` ou `Project/`:

```liodas
import "marae" for Engine
import "utils/math" for Math       // carrega utils/math.liodas
```

## Exemplo completo — coletar moedas

```liodas
import "marae" for Engine

var coins = 0
var coinSpeed = 2.0

var onStart = fn() {
  Engine.log("Colete as moedas!")
}

var onUpdate = fn(dt) {
  // Gira a moeda
  var euler = Engine.getEuler(Engine.entityId)
  Engine.setEuler(Engine.entityId, euler[0], euler[1] + 90.0 * dt, euler[2])
}

var onCollisionEnter = fn(otherId) {
  var name = Engine.getName(otherId)
  if (name == "Player") {
    coins = coins + 1
    Engine.log("Moeda coletada! Total: %(coins)")
    Engine.setActive(Engine.entityId, false)  // some a moeda
  }
}
```

## Exemplo — inimigo que persegue o jogador

Use `Engine.findByName` para localizar o jogador pela hierarquia (guardando o id uma vez) e `Engine.lookAt` para virar a entidade para ele:

```liodas
import "marae" for Engine

var speed = 3.0
var player = 0

var onStart = fn() {
  player = Engine.findByName("Player")   // 0 se não existir
}

var onUpdate = fn(dt) {
  if (player == 0) { return }

  var me = Engine.getPosition(Engine.entityId)
  var p  = Engine.getPosition(player)
  var dx = p[0] - me[0]
  var dz = p[2] - me[2]
  var dist = (dx * dx + dz * dz).sqrt

  if (dist > 0.01) {
    Engine.setVelocity(Engine.entityId, dx / dist * speed, 0.0, dz / dist * speed)
    Engine.lookAt(Engine.entityId, p[0], me[1], p[2])
  }
}
```

## Diferenças e limitações em relação ao C#

- **Sem classes tipadas do SDK** — use `Engine.getProp/setProp` e as funções dedicadas; não há `Entity.Find<T>()` genérico.
- **Listas são 0-indexadas** (`pos[0]`, `pos[1]`, `pos[2]`).
- **Interpolação de string** usa `%(expressão)` dentro de strings.
- **Sem `null` condicional complexo** — cheque `== null` / `!= null`.
- **Módulos `marae` e `meta` são nativos**; `random` também está disponível como módulo opt-in.
- Para lógica pesada por frame (IA complexa, pathfinding real, milhares de entidades), prefira **C#**.

## Teste rápido pelo terminal

```
MaraeEngine.exe --liodas-test
```

Executa um script Liodas de exemplo (System.print, classes, fibers) e sai — útil para validar a VM sem abrir o editor.

## Referências

- `ThirdParty/Liodas/` — fonte completa da linguagem (VM, compilador, módulos).
- `Engine/Scripting/LiodasRuntime.cpp` — módulo nativo `marae` e callbacks de entidade.
- `Docs/Scripting/API.md` — referência da API C# para comparação.
