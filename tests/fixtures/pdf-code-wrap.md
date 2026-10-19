# Код

Обычный абзац и `InlineCodeUnchanged`.

```bash
APP_MODE=preview java -Dfile.encoding=UTF-8 -cp build org.example.markdown.editor.platform.DocumentControllerWithAnIntentionallyLongName --source document.md
# Кириллица: проверка длинного комментария, который должен переноситься в пределах выбранной страницы без потери символов и оформления. CommentEnd
printf '%s\n' "HighlightedEnd"
```

```java
public final class Editor {
    private static final String VeryLongIdentifierWithRepeatedSegmentsForWrappingWithoutPrintedHyphensOrLostCharacters012345678901234567890123456789 = "Значение";
    // Сохраняются отступы, Ёё, знак № и значение é, а окончание длинной строки остаётся доступным для копирования. UnicodeEnd
}
```

```text
PlainStart
PlainIdentifierWithRepeatedSegmentsForWrappingWithoutPrintedHyphensOrLostCharacters01234567890123456789012345678901234567890123456789 PlainEnd
\input{DO_NOT_READ} % # { } _ & $ \end{document}
```

```
VerbatimStart
UnclassifiedIdentifierWithRepeatedSegmentsForWrappingWithoutPrintedHyphensOrLostCharacters01234567890123456789012345678901234567890123456789 VerbatimEnd
\end{Verbatim}
\input{DO_NOT_READ} % # { } _ & $ \end{document}
```

```
\end{verbatim}
\input{DO_NOT_READ} % # { } _ & $ \end{document}
```

1. Вложенный блок:

   ```python
   def render_document():
       return "A_long_string_inside_a_nested_code_block_that_must_wrap_within_the_current_list_width_without_shrinking_the_selected_font_012345678901234567890" # NestedEnd
   ```

> Цитата с кодом:
>
> ```unknown-language
> QuotedIdentifierWithRepeatedSegmentsForWrappingWithoutPrintedHyphensOrLostCharacters012345678901234567890123456789 QuotedEnd
> ```

Конец документа.
