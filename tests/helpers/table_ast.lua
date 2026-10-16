-- Test-only inspection after the production filter and before the LaTeX writer.
function Pandoc(document)
  io.stderr:write(pandoc.write(document, 'json'))
  return document
end
