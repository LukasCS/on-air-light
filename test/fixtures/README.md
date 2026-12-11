Hand-written examples of GitHub's "List workflow runs for a repository" answer, made from the
field names in GitHub's REST API documentation. They are not copies of real API responses.
runs-decoy.json puts "status" and "conclusion" inside head_commit, before the real fields, to
check that the scanner only reads the run's own fields; real answers do not have that.
