package com.example.c64askserver;

import org.slf4j.Logger;
import org.slf4j.LoggerFactory;
import org.springframework.ai.chat.client.ChatClient;
import org.springframework.web.bind.annotation.PostMapping;
import org.springframework.web.bind.annotation.RequestBody;
import org.springframework.web.bind.annotation.RestController;

@RestController
public class AskController {

  private static final Logger LOGGER = LoggerFactory.getLogger(AskController.class);

  private final ChatClient chatClient;

  public AskController(ChatClient chatClient) {
    this.chatClient = chatClient;
  }

  @PostMapping("/ask")
  public Answer ask(@RequestBody Question question) {

    LOGGER.info("Answering question: {}", question);

    return chatClient.prompt()
        .user(question.question())
        .call()
        .entity(Answer.class);
  }

}
