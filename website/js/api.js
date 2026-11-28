window.MARAE_API = [
  {
    id: "ScriptBehaviour",
    title: "ScriptBehaviour",
    blurb: "Base class for user scripts. Attach it through ScriptComponent. MonoBehaviour-style lifecycle.",
    members: [
      "public Entity? gameObject / GameObject",
      "public Transform? transform",
      "virtual void OnEnable() / OnDisable()",
      "virtual void OnStart() / Start()",
      "virtual void OnUpdate(float dt) / Update()",
      "virtual void OnDestroy()",
      "virtual void OnCollisionEnter/Stay/Exit(Collision)",
      "virtual void OnTriggerEnter/Stay/Exit(Collider)",
      "void Invoke(string methodName, float time)"
    ]
  },
  {
    id: "Entity",
    title: "Entity",
    blurb: "Scene object (ECS). Native 64-bit handle with name, tag, layer, active state, and Transform.",
    members: [
      "ulong id",
      "string name / string tag / int layer / bool activeSelf",
      "Transform transform",
      "T GetComponent<T>()",
      "static Entity? Find(string name)",
      "static Entity? FindWithTag(string tag)",
      "static Entity[] FindGameObjectsWithTag(string tag)",
      "static Entity? FindEntityByID(ulong id)",
      "static Entity Instantiate(Entity source)",
      "static void Destroy(Entity entity)"
    ]
  },
  {
    id: "GameObject",
    title: "GameObject",
    blurb: "Unity-style static facade over Entity (Find, Instantiate, Destroy).",
    members: [
      "static Entity? Find(string name)",
      "static Entity? FindWithTag(string tag)",
      "static Entity[] FindGameObjectsWithTag(string tag)",
      "static Entity? FindEntityByID(ulong id)",
      "static Entity Instantiate(Entity source)",
      "static void Destroy(Entity entity)"
    ]
  },
  {
    id: "Transform",
    title: "Transform",
    blurb: "Local and world position, rotation, and scale. Rotate, Translate, and hierarchy support.",
    members: [
      "Vector3 position / localPosition",
      "Quaternion rotation / localRotation",
      "Vector3 eulerAngles / localEulerAngles / localScale",
      "Vector3 forward / right / up",
      "Transform? parent / int childCount",
      "void Translate(Vector3 translation, Space relativeTo)",
      "void Rotate(float x, float y, float z)",
      "void LookAt(Vector3 worldPosition)",
      "Transform GetChild(int index)"
    ]
  },
  {
    id: "Input",
    title: "Input",
    blurb: "Keyboard and mouse input from the C++ host. Axes are normalized with a 0.19 deadzone.",
    members: [
      "static bool GetKey(KeyCode key)",
      "static bool GetKeyDown(KeyCode key)",
      "static bool GetKeyUp(KeyCode key)",
      "static bool GetMouseButton(int button)",
      "static bool GetMouseButtonDown/Up(int button)",
      "static Vector3 mousePosition"
    ]
  },
  {
    id: "Time",
    title: "Time",
    blurb: "Delta time, Play time, and timeScale (0 pauses the game).",
    members: [
      "static float deltaTime / unscaledDeltaTime",
      "static float time / fixedDeltaTime",
      "static float timeScale",
      "static bool isPaused"
    ]
  },
  {
    id: "MeshComponent",
    title: "MeshComponent",
    blurb: "Renderable mesh: asset, visibility, and tint.",
    members: ["string meshName", "bool visible", "Color color"]
  },
  {
    id: "LightComponent",
    title: "LightComponent",
    blurb: "Scene light (directional, point, or spot) through native bindings.",
    members: ["intensity, color, type, and range through the native component"]
  },
  {
    id: "AudioComponent",
    title: "AudioComponent",
    blurb: "Audio source on an entity (WAV, OGG, MP3, and FLAC in the exporter).",
    members: ["clip, volume, loop, and play/stop through the audio host"]
  },
  {
    id: "MaterialComponent",
    title: "MaterialComponent",
    blurb: "Material (.mat) associated with a mesh.",
    members: ["material asset and shader parameters"]
  },
  {
    id: "UI",
    title: "UI (UIButton, UILabel, UIPanel)",
    blurb: "Stubs de UI com onClick, hover e layout. Input do mouse ainda no host C++.",
    members: [
      "UIButton.text / textColor / event Action? onClick",
      "onEnter / onExit / SimulateClick()",
      "UILabel, UIPanel, UIElement (size, backgroundColor)"
    ]
  },
  {
    id: "EventSystem",
    title: "EventSystem",
    blurb: "Generic event bus. Event types implement IEventData.",
    members: [
      "static void Subscribe<T>(Action<T> handler)",
      "static void Unsubscribe<T>(Action<T> handler)",
      "static void Publish<T>(T data)"
    ]
  },
  {
    id: "Math",
    title: "Vector3, Quaternion, Color, Space",
    blurb: "Public math types in MaraeEngine.API.",
    members: [
      "Vector3 (X, Y, Z, zero, operations)",
      "Quaternion",
      "Color (R,G,B,A)",
      "enum Space { Self, World }"
    ]
  }
];

window.MARAE_SAMPLE = `using MaraeEngine;

public class FastRotation : ScriptBehaviour
{
    public float rotationSpeed = 1080.0f;
    public bool rotateY = true;

    public override void OnUpdate(float deltaTime)
    {
        float ry = rotateY ? rotationSpeed * deltaTime : 0.0f;
        transform.Rotate(0.0f, ry, 0.0f);
    }
}`;
