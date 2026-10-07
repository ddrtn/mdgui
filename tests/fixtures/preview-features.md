# Обновлённое превью

## Таблицы

| Возможность | Реализация | Статус |
|:---|:---|:---:|
| Иконки | Векторные SVG | Готово |
| Превью | Нативные компоненты Qt | Готово |

## Mermaid

```mermaid
flowchart LR
    A[Исходный Markdown] --> B{Режим}
    B -->|Правка| C[Редактор]
    B -->|Просмотр| D[Превью]
```

## Подсветка кода

```cpp
// Исходный текст не меняется
const int count = 42;
const char* title = "Markdown";
if (count > 0) {
    showPreview(title);
}
```

```python
def greet(name):
    return f"Привет, {name}!"
```
