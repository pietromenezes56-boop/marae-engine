#include "ScriptGuide.h"

#include <imgui.h>
#include "../../Engine/Localization/Localization.h"
#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace
{
    struct GuidePage
    {
        const char* title;
        const char* intro;
        const char* details;
        const char* code;
    };

    const std::vector<GuidePage>& Pages()
    {
        static const std::vector<GuidePage> pages = {
            {"Comece aqui", "Crie um script C# que roda como componente de uma entidade Marae.",
             "1. No projeto, crie ou abra Assets/Scripts. Projetos antigos podem usar Scripts na raiz.\n"
              "2. Crie um arquivo .cs com uma classe que herda de ScriptBehaviour. A Marae encontra automaticamente a classe no arquivo; não precisa renomear classe para combinar com o arquivo.\n"
             "3. Herde de MaraeEngine.ScriptBehaviour. Não use MonoBehaviour como base.\n"
             "4. Salve e use Compilar scripts C# no editor. Corrija os diagnósticos antes de anexar.\n"
              "5. Arraste o arquivo .cs para o objeto no Hierarchy ou adicione Script C# pelo menu de filho.\n"
             "6. Pressione Play. O código não deve executar no modo Edit.\n\n"
             "O runtime usa Assets/Scripts quando essa pasta existe; Scripts na raiz é fallback para projetos antigos. Mantenha os scripts em uma única pasta ativa: se dividir arquivos entre as duas pastas, os arquivos da pasta ignorada não entrarão na compilação. O SDK MaraeEngine já é fornecido pelo runtime; não instale pacote externo para acessar componentes nativos.",
             "using MaraeEngine;\n\npublic class MeuPrimeiroScript : ScriptBehaviour\n{\n    public float velocidade = 3f;\n\n    public override void OnStart()\n    {\n        if (gameObject != null)\n            gameObject.name = \"Meu objeto em jogo\";\n    }\n\n    public override void OnUpdate(float dt)\n    {\n        if (transform == null) return;\n        transform.Translate(Vector3.forward * (velocidade * dt), Space.World);\n    }\n}"},
             {"Arquivo, compilação e anexação", "O editor compila os arquivos .cs do projeto e associa automaticamente o script ao objeto onde você o colocou.",
             "• Salve o arquivo antes de compilar. O botão de compilação chama a compilação Roslyn real do projeto; o diagnóstico estático do editor não substitui essa compilação.\n"
             "• Mensagens CSxxxx apontam erro de C#. Clique duas vezes em um diagnóstico para navegar à linha quando a mensagem veio do painel local.\n"
              "• A classe do script precisa ser pública, concreta e herdar ScriptBehaviour; mantenha um construtor padrão sem parâmetros. O nome do arquivo e o nome da classe podem ser diferentes.\n"
              "• Se o arquivo tiver várias classes ScriptBehaviour, a Marae escolhe automaticamente a classe cujo nome corresponde ao arquivo. Se nenhuma corresponder, deixe uma classe de script por arquivo.\n"
             "• Se aparecer “tipo não encontrado”, resolva primeiro todos os erros de compilação. Uma compilação com erros pode impedir que os scripts do projeto sejam carregados.\n"
             "• O runtime compila os .cs da pasta de scripts escolhida pelo projeto; Assets/Scripts tem prioridade, Scripts na raiz só é fallback. Evite espalhar fontes nas duas.\n"
             "• O arquivo pode declarar outras classes auxiliares, mas evite duplicar nomes públicos entre arquivos.\n"
             "• Campos públicos são a forma mais simples de expor valores editáveis/serializáveis no Inspector; confira o estado salvo do componente após alterar nomes ou tipos.",
             "using MaraeEngine;\n\npublic class Porta : ScriptBehaviour\n{\n    public float tempoAberta = 2f;\n    private float decorrido;\n\n    public override void OnStart()\n    {\n        decorrido = 0f;\n    }\n\n    public override void OnUpdate(float dt)\n    {\n        decorrido += dt;\n        if (decorrido >= tempoAberta)\n            transform!.position = new Vector3(0f, 3f, 0f);\n    }\n}"},
            {"Ciclo de vida e tempo", "Use callbacks de frame para lógica geral e o passo fixo para lógica física.",
             "Callbacks públicos de ScriptBehaviour: OnEnable(), OnDisable(), OnStart(), Start(), OnUpdate(float dt), Update(), OnFixedUpdate(float fixedDt), FixedUpdate(), OnDestroy(), eventos de colisão e trigger. O invoker chama os pares Marae e aliases (OnStart/Start, OnUpdate/Update, OnFixedUpdate/FixedUpdate); implemente apenas o método desejado de cada par para não duplicar a ação.\n\n"
             "OnStart/Start ocorrem uma vez no início da instância; OnUpdate/Update rodam a cada frame em Play; OnFixedUpdate/FixedUpdate são para o passo de física fixo. OnEnable/OnDisable acompanham habilitação/ativação; OnDestroy é limpeza. Objetos desativados ou scripts desabilitados não recebem atualizações normais.\n\n"
             "Multiplique deslocamentos por dt para que a velocidade não dependa do FPS. Use Time.timeScale para escala/pausa global e Time.unscaledDeltaTime para UI ou temporizadores que devam ignorar essa escala.",
             "using MaraeEngine;\n\npublic class Rotacionar : ScriptBehaviour\n{\n    public float grausPorSegundo = 90f;\n\n    public override void OnUpdate(float dt)\n    {\n        // Rotate recebe radianos; converta graus para radianos.\n        float rad = grausPorSegundo * (MathF.PI / 180f) * dt;\n        transform?.Rotate(0f, rad, 0f, Space.World);\n    }\n}"},
            {"Entidade e hierarquia", "Encontre objetos por nome/tag, clone-os e consulte os componentes conhecidos pelo SDK.",
             "A entidade associada está em gameObject (alias GameObject); transform e rigidbody são atalhos. Entity.Find procura o primeiro nome (case-sensitive), FindWithTag procura uma tag, FindGameObjectsWithTag retorna todas; FindEntityByID localiza pelo ID numérico enquanto a entidade existir.\n\n"
             "GetComponent<T>() e HasComponent<T>() suportam as fachadas conhecidas: MeshComponent, AudioComponent, LightComponent, MaterialComponent, ScriptComponent, Rigidbody, UIElement, AnimationComponent, CameraComponent e GlobalLightComponent. Componentes ausentes retornam null. Nem todo tipo interno da engine é acessível pelo SDK público.\n\n"
             "Entity.Instantiate clona uma entidade e os componentes. Entity.Destroy destrói no fim do frame; DestroyHierarchy inclui descendentes. SetParent/GetChildEntity permitem operar na hierarquia. Guarde Entity.id como identificador da instância, não o nome visual.",
             "Entity? alvo = Entity.FindWithTag(\"Inimigo\");\nif (alvo != null)\n{\n    alvo.transform.position = transform!.position + Vector3.forward * 2f;\n}\n\nEntity? copia = gameObject == null ? null : Entity.Instantiate(gameObject);\nif (copia != null)\n{\n    copia.name = \"Inimigo cópia\";\n    copia.transform.position += Vector3.right * 2f;\n}\n\n// Destruição segura quando necessário:\n// copia?.Destroy();"},
            {"Transformação e matemática", "Transform usa posição/rotação/escala; os vetores e quatérnios pertencem ao namespace MaraeEngine.",
             "position/localPosition são posições mundial/local; localScale é escala local. forward, right e up são direções mundiais rotacionadas. Translate e Rotate recebem Space.Self por padrão; use Space.World para eixos globais.\n\n"
             "Euler, Rotate, RotateAround, Quaternion.Euler e Quaternion.AngleAxis usam radianos na implementação atual. Não passe graus diretamente. Vector3 oferece zero/one/up/forward/right, magnitude, normalized, Normalize, Dot, Cross, Lerp e operações vetoriais. Mathf oferece Abs, Min/Max, Clamp, Clamp01, Lerp, MoveTowards, SmoothStep, seno/cosseno, raiz e funções correlatas. Random está no SDK; confirme membros pela assinatura no autocomplete/arquivos públicos do projeto.\n\n"
             "Use Quaternion para compor rotações 3D sem acumular ângulos de Euler manualmente. Transform.LookAt aponta o eixo forward para uma posição alvo.",
             "Vector3 alvo = new Vector3(5f, 0f, 2f);\ntransform?.LookAt(alvo);\n\nVector3 direcao = (alvo - transform!.position).normalized;\ntransform.position += direcao * (2f * Time.deltaTime);\n\n// Rotação em radianos: meia volta no eixo Y.\ntransform.rotation = Quaternion.Euler(0f, MathF.PI, 0f);"},
            {"Entrada e ações", "Leia teclado, mouse e ações mapeadas durante Play.",
             "Input.GetKey permanece true enquanto a tecla está pressionada; GetKeyDown e GetKeyUp são pulsos de um frame. KeyCode inclui letras, setas, espaço, Escape, teclas de função e códigos do mouse.\n\n"
             "Input.GetMouseButton usa 0 esquerdo, 1 direito, 2 meio; há variantes Down/Up. GetAxis/GetAxisRaw aceitam Horizontal, Vertical, Mouse X e Mouse Y. GetAxis aplica deadzone a eixos de teclado; GetAxisRaw retorna o valor nativo.\n\n"
             "GetMappedAction/Down/Up consultam o mapa do projeto. BindKey, BindMouseButton e ClearBindings alteram bindings. GetActionDown tem fallback para Jump/Flap/Submit e Cancel se o mapa nativo não estiver disponível. Captura de entrada depende de foco do viewport/jogo.",
             "if (Input.GetKeyDown(KeyCode.Space))\n    Pular();\n\nif (Input.GetMouseButtonDown(0))\n    Audio.Play(\"audio_23_3\");\n\nfloat horizontal = Input.GetAxisRaw(\"Horizontal\");\ntransform?.Translate(Vector3.right * horizontal * 4f * Time.deltaTime, Space.World);\n\nif (Input.GetActionDown(\"Jump\"))\n    Pular();"},
            {"Física e colisão", "Configure o Rigidbody no Inspector e altere sua velocidade/impulso pelo script.",
             "Rigidbody expõe enabled, useGravity, isStatic, colliderEnabled, continuousCollision, freezeRotation, collider (ColliderShape), mass, restitution, friction, velocity, angularVelocity e AddImpulse. O wrapper não cria automaticamente um collider: a entidade precisa do componente físico/configuração no Inspector.\n\n"
             "Para controlar um corpo dinâmico, prefira OnFixedUpdate e velocity/impulso. Não sobrescreva position todo frame enquanto o solver está simulando o mesmo corpo, pois isso pode brigar com a física. Static indica corpo imóvel; não espere gravidade nele.\n\n"
             "OnCollisionEnter/Stay/Exit recebem Collision com other, contactPoint, normal e impulse. OnTriggerEnter/Stay/Exit recebem Collider; triggers detectam sobreposição e não são colisão sólida. Verifique que os dois objetos têm colisores habilitados e que a configuração trigger está correta. O runtime nativo encaminha os callbacks quando a simulação os emite; valide colisões na cena concreta.",
             "using MaraeEngine;\n\npublic class Pulo : ScriptBehaviour\n{\n    private bool noChao;\n\n    public override void OnUpdate(float dt)\n    {\n        if (noChao && Input.GetKeyDown(KeyCode.Space) && rigidbody != null)\n        {\n            rigidbody.velocity = new Vector3(rigidbody.velocity.X, 0f, rigidbody.velocity.Z);\n            rigidbody.AddImpulse(Vector3.up * 5f);\n            noChao = false;\n        }\n    }\n\n    public override void OnCollisionEnter(MaraeEngine.Collision.Stubs.Collision c)\n    {\n        if (c.normal.Y > 0.5f) noChao = true;\n    }\n    public override void OnCollisionStay(MaraeEngine.Collision.Stubs.Collision c)\n    {\n        if (c.normal.Y > 0.5f) noChao = true;\n    }\n    public override void OnCollisionExit(MaraeEngine.Collision.Stubs.Collision c)\n    {\n        noChao = false;\n    }\n}"},
            {"Áudio", "Use um ID de fonte para playback global ou controle o AudioComponent anexado.",
             "Audio.Play(sourceId) e PlayById retornam bool indicando se a fonte identificada foi encontrada/iniciada. Copie o ID do asset/fonte no Inspector; não use o nome do arquivo como se fosse o ID.\n\n"
             "AudioComponent.Play/Stop, isPlaying, volume, loop e pitch controlam a fonte da entidade. GetComponent<AudioComponent>() pode retornar null se ela não estiver anexada. Importar um áudio é um passo separado de adicioná-lo à cena como fonte.\n\n"
             "A API pública aqui não expõe ainda mixagem detalhada, efeitos de áudio ou callback de clique de botão. Para botão UI, use o estado de ponteiro exposto e entrada do mouse, ou a integração de eventos implementada pelo projeto.",
             "using MaraeEngine;\n\npublic class SomAoClicar : ScriptBehaviour\n{\n    public string audioId = \"audio_23_3\";\n\n    public override void OnUpdate(float dt)\n    {\n        if (Input.GetMouseButtonDown(0))\n        {\n            bool iniciou = Audio.Play(audioId);\n            if (!iniciou)\n                UnityEngine.Debug.LogWarning(\"ID de áudio não encontrado: \" + audioId);\n        }\n    }\n}"},
            {"UI 2D", "Acesse elementos UI por gameObject.ui e responda a eventos de interface.",
             "UIElement oferece type, enabled, rect, âncoras, rotation, transparency, cornerRadius, borderThickness, fontSize, zIndex, textAlignment, clipsContent, backgroundColor, hoverColor, pressedColor, textColor, borderColor, text, font, imagePath e os controles Slider/Checkbox/Dropdown. Filhos UI usam coordenadas relativas ao retângulo do pai; um pai desabilitado oculta toda a subárvore.\n\n"
             "OnUIClicked é chamado no script anexado ao TextButton/ImageButton. OnUIValueChanged atende Slider, Checkbox e Dropdown; OnUITextChanged atende TextBox. Um script pode alterar outro elemento por Entity.Find(\"Nome\").ui, inclusive mostrar/ocultar com enabled e mudar backgroundColor durante Play. Entidades sem UI retornam null em gameObject.ui.",
             "using MaraeEngine;\n\npublic class AbrirPainel : ScriptBehaviour\n{\n    public string painelName = \"Painel\";\n\n    public override void OnUIClicked(UIElement botao)\n    {\n        Entity? painel = Entity.Find(painelName);\n        UIElement? uiPainel = painel?.ui;\n        if (uiPainel != null)\n            uiPainel.enabled = !uiPainel.enabled;\n\n        botao.backgroundColor = new Color(\n            Random.Range(0f, 1f), Random.Range(0f, 1f), Random.Range(0f, 1f), 1f);\n    }\n}"},
            {"Materiais, luz e câmera", "As fachadas mudam propriedades em componentes que já existem na entidade.",
             "MaterialComponent: albedo, metallic e smoothness. As propriedades metálico e suavidade são limitadas a [0,1]. MeshComponent: meshName, visible e color. LightComponent: enabled, castShadows, useTemperature, distanceSoftening, indirectContribution, type, intensity, color, range, spotAngle, sourceRadius, shadowSoftness, shadowStrength, contactShadowStrength e temperatureKelvin.\n\n"
             "CameraComponent: enabled, previewEnabled, orthographic, fieldOfView, nearClip, farClip e orthographicSize. GlobalLightComponent controla enabled, ambientIntensity/color, exposure, shadowStrength, fogEnabled/color/density/start/end e cloudsEnabled/movement/amount/speed. Sempre verifique null antes de usar GetComponent<T>().\n\n"
             "Essas interfaces editam componentes existentes; elas não criam mesh, câmera ou luz do nada. Propriedades sem binding nativo ativo podem não surtir efeito; use o componente correspondente no Inspector e compile o projeto para detectar incompatibilidade.",
             "MaterialComponent? mat = gameObject?.GetComponent<MaterialComponent>();\nif (mat != null)\n{\n    mat.albedo = new Color(0.1f, 0.5f, 1f, 1f);\n    mat.metallic = 0.2f;\n    mat.smoothness = 0.75f;\n}\n\nLightComponent? luz = gameObject?.GetComponent<LightComponent>();\nif (luz != null)\n{\n    luz.enabled = true;\n    luz.castShadows = true;\n    luz.intensity = 4f;\n}"},
            {"Animação e IDs", "Use o identificador estável do clip para controlar a animação anexada.",
             "AnimationComponent fornece enabled, isPlaying, playOnStart, time, speed, weight, clipName, clipId, currentState, Play(), Play(animationId), Pause(), Stop() e SetBool(parameter, value). O overload Play(id) retorna false se o ID não corresponder ao clip associado.\n\n"
             "Gere/copiei o ID no sistema de animação da Marae e mantenha esse ID no campo do script. O nome visual pode mudar; IDs servem para referência estável. A instância/cena precisa ter AnimationComponent e clip associado.\n\n"
             "Se a animação deve iniciar automaticamente, confira playOnStart no componente e que a entidade está ativa na cena carregada. A chamada de script pressupõe Play; ela não corrige um clip ausente ou não associado.",
             "using MaraeEngine;\n\npublic class AnimarPorta : ScriptBehaviour\n{\n    public string idDoClip = \"animation_01\";\n    private bool iniciou;\n\n    public override void OnStart()\n    {\n        AnimationComponent? anim = gameObject?.GetComponent<AnimationComponent>();\n        if (anim == null) return;\n        iniciou = anim.Play(idDoClip);\n        if (!iniciou)\n            UnityEngine.Debug.LogError(\"Clip não associado ou ID incorreto: \" + idDoClip);\n    }\n}"},
            {"Eventos, temporizadores e depuração", "Use eventos tipados e registre mensagens úteis no painel Debug.",
             "ScriptBehaviour fornece Invoke(method, seconds), InvokeRepeating(method, delay, interval), CancelInvoke(), CancelInvoke(method), IsInvoking() e IsInvoking(method). Os nomes precisam apontar para métodos do próprio script que o invoker consiga chamar.\n\n"
             "MaraeEngine.Events.EventSystem aceita Subscribe<T>, Unsubscribe<T> e Trigger<T>, para tipos que implementam IEventData. Eventos incluídos: SceneLoadedEvent, PlayStateChangedEvent, EntityCreatedEvent e EntityDestroyedEvent. Sempre remova inscrições em OnDisable/OnDestroy para não deixar handlers antigos.\n\n"
             "UnityEngine.Debug.Log, LogWarning e LogError são aliases de compatibilidade que escrevem no log nativo. Isso não significa compatibilidade integral com Unity. Use o painel Debug e a saída da compilação; exceções são registradas pelo runtime, mas erros lógicos precisam de logs/inspeção do estado.",
             "using MaraeEngine;\nusing MaraeEngine.Events;\n\npublic class ObservarPlay : ScriptBehaviour\n{\n    public override void OnEnable()\n    {\n        EventSystem.Subscribe<PlayStateChangedEvent>(AoMudarPlay);\n    }\n\n    public override void OnDisable()\n    {\n        EventSystem.Unsubscribe<PlayStateChangedEvent>(AoMudarPlay);\n    }\n\n    private void AoMudarPlay(PlayStateChangedEvent e)\n    {\n        UnityEngine.Debug.Log(\"Play ativo: \" + e.IsPlaying);\n    }\n}"},
            {"Erros comuns e limites da API", "Diagnostique do mais básico ao mais específico antes de alterar o runtime.",
             "CS0101/CS0111: há tipos/métodos duplicados; procure cópias em todas as pastas compiladas. CS0246: namespace/tipo não existe ou falta using MaraeEngine. CS1061: o método/propriedade não pertence à API pública atual. CS8602: trate referência possivelmente nula. Tipo não resolvido no Inspector: compile sem erros e confira nome público do tipo/componente.\n\n"
             "Se um comando não funciona em Play: confirme que o script está anexado à entidade certa, habilitado, que a entidade está ativa, que a cena está em execução, que o foco/input chega ao viewport e que o componente/ID existe. Imprima valores e use IDs exatos.\n\n"
             "Unity compatibility is partial. UnityEngineCompat only provides wrappers present in the SDK; a namespace does not imply full Unity API coverage. Arbitrary scene loading, generic component creation, a UIElement onClick callback, networking and standard coroutines are not available. Physics.Raycast(origin, direction, out hit, maxDistance, layerMask, includeTriggers) queries enabled physics colliders and returns entity, point, normal and distance. Use MaraeApi.Version and this reference for the active contract.",
             "// Exemplo defensivo: validar dependências em OnStart.\npublic override void OnStart()\n{\n    if (gameObject == null)\n    {\n        UnityEngine.Debug.LogError(\"Script sem entidade associada.\");\n        return;\n    }\n\n    if (!gameObject.HasComponent<MaraeEngine.Rigidbody>())\n        UnityEngine.Debug.LogWarning(\"Adicione/configure Física no Inspector.\");\n\n    UnityEngine.Debug.Log(\"Script iniciado em: \" + gameObject.name +\n                         \" | Entity ID: \" + gameObject.id);\n}"}
            ,
            {"Referência de tipos e propriedades", "Resumo navegável do SDK MaraeEngine 1.0.",
             "Base: ScriptBehaviour; entidades: Entity e GameObject; transformação: Transform; matemática: Vector3, Quaternion, Color, Space, Mathf e Random; enumerações: KeyCode, ColliderShape, LightType, UIElementType e UITextAlignment.\n\n"
             "Tempo: Time.deltaTime, unscaledDeltaTime, time, fixedDeltaTime, timeScale, isPaused. Mathf: PI, Deg2Rad, Rad2Deg, Abs, Sign, Min, Max, Clamp, Clamp01, Lerp, InverseLerp, MoveTowards, Repeat, PingPong, SmoothStep, Sqrt, Pow, Sin, Cos, Tan, Atan2, Floor, Ceil, Round, Approximately. Random: value, Range(int/float), InsideUnitSphere, OnUnitSphere. Navigation.FindPath(start, destination) retorna pontos ou array vazio se não houver caminho/NavMesh válido.\n\n"
             "Entity: id/name/activeSelf/tag/layer/transform/ui/rigidbody/camera/animation/globalLight/HasUI/HasComponent<T>/GetComponent<T>/Find/FindWithTag/FindGameObjectsWithTag/FindEntityByID/Instantiate/Destroy/DestroyHierarchy. Transform: localPosition/position/localRotation/rotation/localScale/localEulerAngles/eulerAngles/forward/right/up/Translate/Rotate/RotateAround/LookAt/SetParent/parent/childCount/GetChild/GetChildEntity/layer.\n\n"
             "Input: GetKey/Down/Up, IsKeyDown/Pressed/Released, GetMouseButton/Down/Up, mousePosition, GetAxis/GetAxisRaw, GetMappedAction/Down/Up, GetAction/Down, BindKey, BindMouseButton, ClearBindings, SetAxisDeadZone, leftMouse/rightMouse/middleMouse. Rigidbody: enabled/useGravity/isStatic/colliderEnabled/continuousCollision/freezeRotation/collider/mass/restitution/friction/velocity/angularVelocity/AddImpulse.\n\n"
             "Audio: Audio.Play/PlayById; AudioComponent Play/Stop/isPlaying/volume/loop/pitch. Animação: enabled/isPlaying/playOnStart/time/speed/weight/clipName/clipId/currentState/Play/Pause/Stop/SetBool. Camera: enabled/previewEnabled/orthographic/fieldOfView/nearClip/farClip/orthographicSize. Mesh: meshName/visible/color. Material: albedo/metallic/smoothness.\n\n"
             "Light: enabled/castShadows/useTemperature/distanceSoftening/indirectContribution/type/intensity/color/range/spotAngle/sourceRadius/shadowSoftness/shadowStrength/contactShadowStrength/temperatureKelvin. GlobalLight: enabled/ambientIntensity/ambientColor/exposure/shadowStrength/fogEnabled/fogColor/fogDensity/fogStart/fogEnd/cloudsEnabled/cloudMovementEnabled/cloudAmount/cloudSpeed. UIElement: veja a seção UI 2D. ScriptBehaviour: callbacks, Invoke/InvokeRepeating/CancelInvoke/IsInvoking/Call. EventSystem: Subscribe/Unsubscribe/Trigger; eventos padrão SceneLoadedEvent, PlayStateChangedEvent, EntityCreatedEvent, EntityDestroyedEvent. Veja os arquivos públicos do SDK para assinaturas completas; a referência acompanha MaraeApi.Version.",
             "Entity? alvo = Entity.FindWithTag(\"Player\");\nif (alvo != null)\n{\n    alvo.transform.localScale = Vector3.one * 1.25f;\n    Rigidbody? corpo = alvo.GetComponent<Rigidbody>();\n    if (corpo != null)\n    {\n        corpo.useGravity = true;\n        corpo.continuousCollision = true;\n    }\n}\n\nColor ciano = Color.Cyan;\nColor personalizado = Color.FromByte(20, 120, 255);"},
            {"Liodas — getting started", "Liodas is Marae's interpreted scripting language, embedded in the editor and game runtime.",
             "Create a .liodas file from the entity Script section, the Add Component menu, or the Assets panel. Attach it to the entity that should own the behavior, save it, then press Play. No separate compile step is required. The built-in guide button opens this reference without leaving the editor.\n\n"
             "A Liodas script is a module, not a class. Top-level variables live for that script instance. A scene may use C# and Liodas on different entities. Liodas is convenient for short gameplay logic; use C# for CPU-heavy work or when you need the broader typed SDK.",
             "import \"marae\" for Engine\n\nvar speed = 4.0\n\nvar onStart = fn() {\n  Engine.log(\"Player ready: %(Engine.getName(Engine.entityId))\")\n}\n\nvar onUpdate = fn(dt) {\n  var axis = Engine.inputAxis(\"Horizontal\")\n  var velocity = Engine.getVelocity(Engine.entityId)\n  Engine.setVelocity(Engine.entityId, axis * speed, velocity[1], velocity[2])\n}"},
            {"Liodas — syntax", "A practical Wren-derived syntax reference for variables, functions, collections, control flow, and modules.",
             "Use var for mutable values; const for constants. Functions are fn(...) closures. Lists use zero-based indices; maps use key/value pairs. Strings interpolate expressions with %(expression).\n\n"
             "Operators: + - * / %, comparisons == != < > <= >=, boolean && || ! (and/or/not aliases are also accepted). Compound assignment supports += -= *= /= %= on variables, fields, and properties; not on list subscripts.\n\n"
             "Control flow: if/else/elif, for (item in collection), inclusive ranges such as 1..5, and while. Comments use // or /* ... */. Import a project module with import \"path/name\" for Alias; the Marae native module is import \"marae\" for Engine.",
             "import \"marae\" for Engine\n\nvar speed = 4.0\nconst maximum = 10\nvar double = fn(value) { return value * 2 }\n\nvar position = [1.0, 2.0, 3.0]\nposition.add(4.0)\nvar stats = {\"health\": 100, \"score\": 0}\nstats[\"score\"] += 10\n\nif (stats[\"health\"] > 0) {\n  for (i in 1..3) { Engine.log(\"step %(i)\") }\n} else {\n  Engine.log(\"defeated\")\n}\n\nvar distance = (9.0 * 9.0).sqrt"},
            {"Liodas — lifecycle and debugging", "Understand when the runtime invokes entity-script callbacks and how to find common setup errors.",
             "Supported callbacks: onStart(), onUpdate(dt), onFixedUpdate(dt), onCollisionEnter(otherId), onCollisionStay(otherId), onCollisionExit(otherId), and onDestroy(). Missing callbacks are optional. onStart is attempted once per component; onUpdate runs per frame and onFixedUpdate uses the physics step. Collision callbacks arrive only when the physics system reports a contact/trigger event.\n\n"
             "The engine injects entityId into the module. Serialized Inspector values are injected before the source only for simple numbers, booleans, and strings; arrays/objects and identifiers beginning with underscore are skipped. Avoid declaring a second top-level variable with the same name.\n\n"
             "When nothing runs: confirm the component is attached to the intended entity, enabled, the file is saved, the project is in Play, and the runtime reports no Liodas load error. Check the Debug panel for runtime messages. Liodas does not use the C# Roslyn compile button.",
             "import \"marae\" for Engine\n\nvar elapsed = 0.0\n\nvar onStart = fn() {\n  Engine.log(\"Liodas started for entity %(Engine.entityId)\")\n}\n\nvar onUpdate = fn(dt) {\n  elapsed += dt\n}\n\nvar onCollisionEnter = fn(otherId) {\n  Engine.log(\"Contact with entity %(otherId)\")\n}\n\nvar onDestroy = fn() {\n  Engine.log(\"Liodas entity destroyed\")\n}"},
            {"Liodas — Engine API reference", "The complete native Engine surface registered by LiodasRuntime.cpp.",
             "Identity/time: log(message), time, deltaTime, entityId, entityCount(). Transform: getPosition/setPosition, getEuler/setEuler (degrees), getScale/setScale, getActive/setActive, getName/setName, getTag/setTag. Movement: translate (local-space delta), rotate (accumulated degrees), lookAt (+Z forward), getForward/getRight/getUp.\n\n"
             "Search/hierarchy: findByName, findByTag, findAllByTag, getParent, getChildCount, getChild, getChildren, setParent. Missing entity IDs are 0; missing property reads return null; mutators return bool where applicable.\n\n"
             "Physics: raycast(origin, direction, maxDistance) returns [] or [entityId, hitX, hitY, hitZ, normalX, normalY, normalZ, distance]; get/set/addVelocity, get/setMass, get/setUseGravity. Light: enableLight(id, type), disableLight, setLightColor, setLightIntensity, setLightRange. Particle: enableParticles, disableParticles, setParticleRate, burstParticles.\n\n"
             "UI: enableUI(id, \"TextButton\") or numeric type 0..11, disableUI, uiSetText, uiSetPosition, uiSetSize, uiSetColor (RGBA 0..1), uiSetValue. InputMap: inputAction/inputActionDown/inputActionUp/inputAxis. Audio: playSound(path, volume, pitch), playSoundAt(entityId, path, volume, pitch), stopSound(voiceId), setMasterVolume, setGroupVolume. Animation: animPlay/Pause/Stop, animSetSpeed, animIsPlaying. Navigation: findPath(startXYZ, destinationXYZ) returns the runtime path string; an empty string means no path was returned.\n\n"
             "Creation: createEntity, spawn(type,x,y,z), instantiate(id), setParent, destroy, destroyHierarchy. Generic properties: getProp/setProp/getProps; see the full Markdown reference for supported keys and read-only UI state.",
             "import \"marae\" for Engine\n\nvar onStart = fn() {\n  // Name-based UI types are case-insensitive. Numeric codes are also supported.\n  var ok = Engine.enableUI(Engine.entityId, \"TextButton\")\n  if (ok) {\n    Engine.uiSetText(Engine.entityId, \"Start\")\n    Engine.uiSetPosition(Engine.entityId, 32.0, 32.0)\n    Engine.uiSetSize(Engine.entityId, 180.0, 48.0)\n    Engine.uiSetColor(Engine.entityId, 0.1, 0.35, 0.8, 1.0)\n  } else {\n    Engine.log(\"Could not create UI component\")\n  }\n}\n\nvar onUpdate = fn(dt) {\n  if (Engine.inputActionDown(\"Jump\")) {\n    Engine.log(\"Jump pressed\")\n  }\n}"},
            {"Liodas — all callable signatures", "Searchable signatures for every static function currently registered on Engine.",
             "Time/identity: log(message), deltaTime, time, entityId, entityCount(). Transform: getPosition(id), setPosition(id,x,y,z), getEuler(id), setEuler(id,x,y,z), getScale(id), setScale(id,x,y,z), getActive(id), setActive(id,bool), getName(id), setName(id,name), getTag(id), setTag(id,tag). Movement: translate(id,dx,dy,dz), rotate(id,rx,ry,rz), lookAt(id,x,y,z), getForward(id), getRight(id), getUp(id).\n\n"
             "Search/hierarchy: findByName(name), findByTag(tag), findAllByTag(tag), getParent(id), getChildCount(id), getChild(id,index), getChildren(id), setParent(child,parent). Physics: raycast(ox,oy,oz,dx,dy,dz,maxDistance), getVelocity(id), setVelocity(id,x,y,z), addVelocity(id,x,y,z), getMass(id), setMass(id,mass), getUseGravity(id), setUseGravity(id,bool).\n\n"
             "Lights: enableLight(id,type), disableLight(id), setLightColor(id,r,g,b), setLightIntensity(id,value), setLightRange(id,value). Particles: enableParticles(id), disableParticles(id), setParticleRate(id,value), burstParticles(id,count). UI: enableUI(id,typeNameOrCode), disableUI(id), uiSetText(id,text), uiSetPosition(id,x,y), uiSetSize(id,w,h), uiSetColor(id,r,g,b,a), uiSetValue(id,value).\n\n"
             "Create/lifecycle: createEntity(), spawn(type,x,y,z), instantiate(id), setParent(child,parent), destroy(id), destroyHierarchy(id). Properties: getProp(id,key), setProp(id,key,value), getProps(id). Input Map: inputAction(name), inputActionDown(name), inputActionUp(name), inputAxis(name). Audio: playSound(path,volume,pitch), playSoundAt(id,path,volume,pitch), stopSound(voiceId), setMasterVolume(volume), setGroupVolume(group,volume). Animation: animPlay(id), animPause(id), animStop(id), animSetSpeed(id,speed), animIsPlaying(id). Navigation: findPath(sx,sy,sz,dx,dy,dz).",
             "import \"marae\" for Engine\n\nvar onStart = fn() {\n  var id = Engine.entityId\n  Engine.setName(id, \"MovingPlatform\")\n  Engine.setTag(id, \"Platform\")\n  Engine.setEuler(id, 0.0, 15.0, 0.0)\n  Engine.setScale(id, 2.0, 0.25, 2.0)\n  Engine.setProp(id, \"mass\", 4.0)\n  Engine.setProp(id, \"useGravity\", false)\n  Engine.log(\"Entities: %(Engine.entityCount())\")\n}"},
            {"Liodas — generic properties and limits", "Use getProp/setProp for exposed component fields, while respecting component and mutability requirements.",
             "Entity keys: name, active, position, euler, scale, color. Physics keys: velocity, mass, useGravity, isStatic, isTrigger, restitution, friction, physicsEnabled, colliderEnabled, collider, physicsLayer, collisionMask, continuousCollision, freezeRotation. Component-prefixed keys: light.*, ui.*, cam.*, fx.*. A prefixed property only exists when that entity has the corresponding component.\n\n"
             "UI hovered/pressed/focused are runtime read-only. UI visible is an alias for enabled. UI textColor/bgColor/fillColor and particle startColor/endColor require four-item lists. getProps returns only properties applicable to the entity; unsupported keys return null on read and false on write.\n\n"
             "These are the functions exposed by Marae, not the entire Wren standard library. Liodas does not expose a general C# reflection system, arbitrary component construction, or full equivalence with the C# SDK. findPath depends on the project's navigation implementation and available data.",
             "import \"marae\" for Engine\n\nvar onStart = fn() {\n  var id = Engine.entityId\n  var body = Engine.getProp(id, \"mass\")\n  if (body != null) {\n    Engine.setProp(id, \"mass\", body + 0.5)\n  }\n\n  var light = Engine.getProp(id, \"light.intensity\")\n  if (light != null) {\n    Engine.setProp(id, \"light.intensity\", light * 0.8)\n  }\n}"},
            {"Liodas — recipes", "Copyable patterns for moving an entity, following a target, and cloning an entity after contact.",
             "Use onStart to cache IDs that do not change; use dt to make per-frame motion independent of frame rate. For physics-driven objects, update velocity in onFixedUpdate rather than repeatedly teleporting position. A clone copies the source entity and its components; verify the returned ID before using it.",
             "import \"marae\" for Engine\n\nvar target = 0\nvar speed = 3.0\n\nvar onStart = fn() {\n  target = Engine.findByName(\"Player\")\n}\n\nvar onUpdate = fn(dt) {\n  if (target == 0) { return }\n  var me = Engine.getPosition(Engine.entityId)\n  var p = Engine.getPosition(target)\n  var dx = p[0] - me[0]\n  var dz = p[2] - me[2]\n  var distance = (dx * dx + dz * dz).sqrt\n  if (distance > 0.01) {\n    Engine.setVelocity(Engine.entityId, dx / distance * speed, 0.0, dz / distance * speed)\n    Engine.lookAt(Engine.entityId, p[0], me[1], p[2])\n  }\n}\n\nvar onCollisionEnter = fn(otherId) {\n  if (Engine.getName(otherId) == \"Player\") {\n    var copy = Engine.instantiate(Engine.entityId)\n    if (copy != 0) {\n      Engine.setTag(copy, \"Enemy\")\n    }\n  }\n}"}
        };
        return pages;
    }

    std::string Lower(std::string value)
    {
        std::transform(value.begin(), value.end(), value.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }
}

void ScriptGuide::Render(bool* open, bool preferLiodas)
{
    if (!open || !*open) return;

    static int selected = 0;
    static int lastRequestedLanguage = -1;
    const int requestedLanguage = preferLiodas ? 1 : 0;
    if (lastRequestedLanguage != requestedLanguage)
    {
        const auto& allPages = Pages();
        const char* requestedPrefix = preferLiodas ? "Liodas —" : "Comece aqui";
        for (int i = 0; i < static_cast<int>(allPages.size()); ++i)
        {
            if (std::string(allPages[static_cast<size_t>(i)].title).rfind(requestedPrefix, 0) == 0)
            {
                selected = i;
                break;
            }
        }
        lastRequestedLanguage = requestedLanguage;
    }

    ImGui::SetNextWindowSize(ImVec2(980.0f, 700.0f), ImGuiCond_FirstUseEver);
    const char* windowTitle = preferLiodas
        ? "Liodas Guide — Marae Engine##script-guide"
        : UI("Documentação de scripts Marae##script-guide");
    if (!ImGui::Begin(windowTitle, open, ImGuiWindowFlags_NoCollapse))
    {
        ImGui::End();
        return;
    }

    if (preferLiodas)
        ImGui::TextWrapped("Liodas scripting and Marae's native Engine API. Save the script and press Play; this language does not use the C# compile button.");
    else
        ImGui::TextWrapped(UI("Referência integrada das linguagens de scripting. C# usa o SDK público MaraeEngine; Liodas usa o módulo nativo 'marae'. Compile (C#) ou dê Play (Liodas) para validar o estado exato do runtime."));
    ImGui::Separator();

    static char search[160] = {};
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint(UI("##script-guide-search"), preferLiodas ? "Search topics, API, or errors..." : UI("Buscar tópico, API ou erro..."), search, sizeof(search));

    const auto& pages = Pages();
    const std::string query = Lower(search);
    std::vector<int> visiblePages;
    visiblePages.reserve(pages.size());
    for (int i = 0; i < static_cast<int>(pages.size()); ++i)
    {
        const auto& page = pages[static_cast<size_t>(i)];
        const std::string haystack = Lower(std::string(page.title) + " " + page.intro + " " + page.details + " " + page.code);
        if (query.empty() || haystack.find(query) != std::string::npos)
            visiblePages.push_back(i);
    }
    if (!visiblePages.empty() &&
        std::find(visiblePages.begin(), visiblePages.end(), selected) == visiblePages.end())
        selected = visiblePages.front();

    const float navWidth = 245.0f;
    ImGui::BeginChild(UI("##script-guide-nav"), ImVec2(navWidth, 0.0f), true);
    for (int i : visiblePages)
    {
        const auto& page = pages[static_cast<size_t>(i)];
        if (ImGui::Selectable(UI(page.title), selected == i)) selected = i;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild(UI("##script-guide-content"), ImVec2(0.0f, 0.0f), true, ImGuiWindowFlags_HorizontalScrollbar);
    if (visiblePages.empty())
        ImGui::TextWrapped(preferLiodas ? "No topic matches this search." : UI("Nenhum tópico corresponde à busca."));
    else
    {
        const GuidePage& page = pages[static_cast<size_t>(selected)];
        ImGui::TextColored(ImVec4(0.35f, 0.72f, 1.0f, 1.0f), "%s", UI(page.title));
        ImGui::TextWrapped("%s", UI(page.intro));
        ImGui::Separator();
        ImGui::TextWrapped("%s", UI(page.details));
        ImGui::Spacing();
        ImGui::TextUnformatted(preferLiodas ? "Example" : "Exemplo");
        ImGui::SameLine();
        if (ImGui::SmallButton(UI("Copiar código"))) ImGui::SetClipboardText(page.code);
        ImGui::BeginChild(UI("##script-guide-code"), ImVec2(0.0f, 260.0f), true, ImGuiWindowFlags_HorizontalScrollbar);
        ImGui::TextUnformatted(page.code);
        ImGui::EndChild();
    }
    ImGui::EndChild();
    ImGui::End();
}
